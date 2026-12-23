#include "minimax.h"
#include <stdatomic.h>
#include <stdint.h>

// Bitmask flags reported internally by process_absence/expectiminimax.
#define SEARCH_FLAG_HIT_HORIZON (1 << 0) // depth == 0 reached
#define SEARCH_FLAG_PRUNED (1 << 1)      // pick_loss_evaluation used

// Below this root-score probability, rare pick branches are estimated with pick_loss_evaluation instead of expanded.
#define PROB_EPS 0.03f

// --- Transposition table (2-way associative, 65,536 buckets * 32 B = 2.0 MB) ---
// slot[0] prefers exact or deeper entries; slot[1] is always-replace.
#define TT_BUCKET_BITS 16
#define TT_NUM_BUCKETS (1u << TT_BUCKET_BITS)
#define TT_BUCKET_MASK (TT_NUM_BUCKETS - 1u)
#define TT_MIN_DEPTH 2
#define TT_MAX_DEPTH 120

#define TT_FLAG_VALID       (1u << 0)
#define TT_FLAG_EXACT_TERM  (1u << 1) // unpruned & !hit_horizon -> exact at all depths and path_probs
#define TT_FLAG_PRUNED      (1u << 2)
#define TT_FLAG_HIT_HORIZON (1u << 3)

typedef struct {
    uint64_t lock;
    float score;
    uint16_t path_prob;
    int8_t depth;
    uint8_t flags;
} TTEntry;

typedef struct {
    TTEntry slot[2];
} TTBucket;

TTBucket TRANSPOSITION_TABLE[TT_NUM_BUCKETS];

uint64_t tt_mix64(uint64_t x){
    x ^= x >> 30;
    x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27;
    x *= 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

void tt_hash(Game *g, int root_turn, uint32_t *index, uint64_t *lock){
    int empty = snake_is_empty(&g->snake);
    int left = empty ? 0 : g->snake.left;
    int right = empty ? 0 : g->snake.right;
    if(!empty && left > right){
        int tmp = left;
        left = right;
        right = tmp;
    }
    uint64_t meta = (uint64_t)left
        | ((uint64_t)right << 8)
        | ((uint64_t)empty << 16)
        | ((uint64_t)g->turn << 17)
        | ((uint64_t)g->pass_counter << 21)
        | ((uint64_t)root_turn << 25);

    uint64_t h0 = meta ^ 0x9e3779b97f4a7c15ULL;
    uint64_t h1 = meta ^ 0x517cc1b727220a95ULL;
    for(int p = 0; p <= NP; p++){
        uint64_t word = ((uint64_t)g->hands.possible[p] << 8) | g->hands.hand_sizes[p];
        h0 = ((h0 ^ (h0 >> 32)) ^ word) * 0x9e3779b97f4a7c15ULL;
        h1 = ((h1 ^ (h1 >> 32)) + word) * 0xbf58476d1ce4e5b9ULL;
    }
    *index = (uint32_t)(tt_mix64(h0) & TT_BUCKET_MASK);
    *lock = tt_mix64(h1);
}

uint16_t tt_quantize_prob(float path_prob){
    if(path_prob <= 0.0f)
        return 0;
    if(path_prob >= 1.0f)
        return 65535u;
    return (uint16_t)(path_prob * 65535.0f);
}

int tt_probe(uint32_t index, uint64_t lock, int tt_depth, float eps, uint16_t quantized_prob, float *out_score, int *out_flags){
    TTBucket *bucket = &TRANSPOSITION_TABLE[index];
    for(int s = 0; s < 2; s++){
        TTEntry *entry = &bucket->slot[s];
        uint8_t flags = entry->flags;
        if(!(flags & TT_FLAG_VALID) || entry->lock != lock)
            continue;
        if(flags & TT_FLAG_EXACT_TERM){
            *out_score = entry->score;
            *out_flags = 0;
            return 1;
        }
        if(entry->depth == tt_depth){
            if(!(flags & TT_FLAG_PRUNED)){
                *out_score = entry->score;
                *out_flags = (flags & TT_FLAG_HIT_HORIZON) ? SEARCH_FLAG_HIT_HORIZON : 0;
                return 1;
            }
            // Pruned entries are sound to reuse when pruning is active and stored path_prob >= current path_prob.
            if(eps > 0.0f && quantized_prob <= entry->path_prob){
                *out_score = entry->score;
                *out_flags = SEARCH_FLAG_PRUNED | ((flags & TT_FLAG_HIT_HORIZON) ? SEARCH_FLAG_HIT_HORIZON : 0);
                return 1;
            }
        }
    }
    return 0;
}

void tt_store(uint32_t index, uint64_t lock, int tt_depth, uint16_t quantized_prob, float score, int flags){
    uint8_t entry_flags = TT_FLAG_VALID
        | ((flags == 0) ? TT_FLAG_EXACT_TERM : 0u)
        | ((flags & SEARCH_FLAG_PRUNED) ? TT_FLAG_PRUNED : 0u)
        | ((flags & SEARCH_FLAG_HIT_HORIZON) ? TT_FLAG_HIT_HORIZON : 0u);
    int8_t depth_byte = (int8_t)tt_depth;
    TTBucket *bucket = &TRANSPOSITION_TABLE[index];
    for(int s = 0; s < 2; s++){
        TTEntry *entry = &bucket->slot[s];
        if((entry->flags & TT_FLAG_VALID) && entry->lock == lock){
            if(entry->flags & TT_FLAG_EXACT_TERM)
                return;
            int replaces_same_depth =
                (!(entry_flags & TT_FLAG_PRUNED) && (entry->flags & TT_FLAG_PRUNED)) ||
                ((entry_flags & TT_FLAG_PRUNED) && (entry->flags & TT_FLAG_PRUNED) && quantized_prob > entry->path_prob);
            if((entry_flags & TT_FLAG_EXACT_TERM) || depth_byte > entry->depth ||
                (depth_byte == entry->depth && replaces_same_depth)){
                entry->score = score;
                entry->path_prob = quantized_prob;
                entry->depth = depth_byte;
                entry->flags = entry_flags;
            }
            return;
        }
    }
    TTEntry *primary = &bucket->slot[0];
    TTEntry *target;
    if(!(primary->flags & TT_FLAG_VALID) ||
        ((entry_flags & TT_FLAG_EXACT_TERM) && !(primary->flags & TT_FLAG_EXACT_TERM)) ||
        (!(primary->flags & TT_FLAG_EXACT_TERM) && depth_byte >= primary->depth)){
        if(primary->flags & TT_FLAG_VALID)
            bucket->slot[1] = *primary;
        target = primary;
    } else {
        target = &bucket->slot[1];
    }
    target->lock = lock;
    target->score = score;
    target->path_prob = quantized_prob;
    target->depth = depth_byte;
    target->flags = entry_flags;
}

float expectiminimax(Game *g, int depth, int root_turn, float path_prob, float eps, int *nodes, int *out_flags);

volatile _Atomic int32_t FALLBACK = 0;

KEEPALIVE
volatile uintptr_t get_fallback_ptr(){
    return (uintptr_t)&FALLBACK;
}

KEEPALIVE
int get_fallback(){
    return atomic_load_explicit(&FALLBACK, memory_order_seq_cst);
}

void set_fallback(){
    atomic_store_explicit(&FALLBACK, 1, memory_order_seq_cst);
}

KEEPALIVE
void reset_fallback(){
    atomic_store_explicit(&FALLBACK, 0, memory_order_seq_cst);
}

#ifdef _WIN32
WINBOOL interrupt_search(DWORD ctrl_type){
    if (ctrl_type == CTRL_C_EVENT) {
        set_fallback();
        SetConsoleCtrlHandler((PHANDLER_ROUTINE)interrupt_search, FALSE);
        return TRUE;
    }
    return FALSE;
}
#endif

float max(float x, float y){
    if(x > y)
        return x;
    return y;
}

float min(float x, float y){
    if(x < y)
        return x;
    return y;
}

// Scores are from player 1's perspective (positive favors player 1, negative favors player 0).
int is_maximizing(int player){
    return player != 0;
}

float endgame_evaluation(Game *g){
    int weights[NP] = {0};
    for(int i = 0; i < NP; i++) {
        weights[i] = weight(&g->hands, i);
    }
    return weights[0] * (weights[0] > weights[1]) - weights[1] * (weights[1] > weights[0]);
}

float heuristic_evaluation(Game *g){
    return weight(&g->hands, 0) - weight(&g->hands, 1);
}

float pick_loss_evaluation(Game *g){ // estimated eval after g->turn picks from the boneyard until hitting a playable tile
    uint32_t play_mask = snake_play_mask(&g->snake);
    uint32_t boneyard_solid = solid_mask(BONEYARD, &g->hands);
    uint32_t boneyard_liquid = liquid_mask(BONEYARD, &g->hands);

    uint32_t playable_solid = boneyard_solid & play_mask;
    float n_playable = (float)__builtin_popcount(playable_solid);
    float w_playable = (float)mask_weight(playable_solid);
    int possible_liquid = __builtin_popcount(boneyard_liquid); // dominoes that could be in the boneyard
    int actual_liquid = g->hands.hand_sizes[BONEYARD] - __builtin_popcount(boneyard_solid); // how many of them are actually in the boneyard
    if(possible_liquid > 0 && actual_liquid > 0){
        float prob = (float) actual_liquid / possible_liquid; // probability a particular liquid domino is in the boneyard
        uint32_t playable_liquid = boneyard_liquid & play_mask;
        n_playable += (float)__builtin_popcount(playable_liquid) * prob;
        w_playable += (float)mask_weight(playable_liquid) * prob;
    }

    // negative hypergeometric: (U / (n_playable + 1)) * (unplayable_weight / U) -> U cancels
    float pick_loss = (weight(&g->hands, BONEYARD) - w_playable) / (n_playable + 1.0f);
    int sign = is_maximizing(g->turn) ? -1 : 1;
    return heuristic_evaluation(g) + sign * pick_loss;
}

void process_absence(Game *g, Hands *anchor, float *pass_score, float *prob, int n, int depth, int root_turn, float path_prob, float eps, int *nodes, int *flags){
    *prob = pass_probability_from_num_moves(g, n);
    if(*prob != 0){
        float branch_prob = path_prob * (*prob);
        if(boneyard_is_pickable(&g->hands)){ // we have to handle picking from the boneyard
            if(is_passing(g, BONEYARD)){ // there is no playable domino left in the boneyard, we will pick it all.
                Move pick_all_of_boneyard;
                pick_all_of_boneyard.type = IMPERFECT_PICK;
                pick_all_of_boneyard.imperfect_pick.count = g->hands.hand_sizes[BONEYARD];
                imperfect_pick(g, pick_all_of_boneyard);
                int sf = 0;
                *pass_score = expectiminimax(g, depth, root_turn, branch_prob, eps, nodes, &sf);
                *flags |= sf;
                undo_imperfect_pick(g, anchor);
            } else {
                absence_event(g);
                if(branch_prob < eps){ // to reduce the branching factor, rare picks are estimated by the average weight difference after picking from the boneyard
                    Move picking_moves[DCOUNT];
                    int nperf = 0;
                    if(hand_is_solid(BONEYARD, &g->hands) && g->hands.hand_sizes[BONEYARD] == 1)
                        get_perfect_picking_moves(g, picking_moves, &nperf);
                    if(nperf == 1){
                        perfect_pick(g, picking_moves[0]);
                        int sf = 0;
                        *pass_score = expectiminimax(g, depth, root_turn, branch_prob, eps, nodes, &sf);
                        *flags |= sf;
                        undo_perfect_pick(g, anchor);
                    } else {
                        *pass_score = pick_loss_evaluation(g);
                        *flags |= SEARCH_FLAG_PRUNED;
                    }
                } else {
                    Hands post_absence = g->hands;
                    if(hand_is_solid(BONEYARD, &g->hands) || g->turn == root_turn){ // do not introduce uncertainty by doing imperfect picks if either boneyard is known or it is the root player's turn.
                        Move perfect_picking_moves[DCOUNT];
                        int nperf;
                        get_perfect_picking_moves(g, perfect_picking_moves, &nperf);
                        *pass_score = 0;
                        if(nperf > 0){
                            float child_p = branch_prob / nperf;
                            for(int i = 0; i < nperf; i++){
                                perfect_pick(g, perfect_picking_moves[i]);
                                int sf = 0;
                                *pass_score += expectiminimax(g, depth - 1, root_turn, child_p, eps, nodes, &sf);
                                *flags |= sf;
                                undo_perfect_pick(g, &post_absence);
                            }
                            *pass_score /= nperf;
                        }
                    } else { // TODO: explore imperfect picks of all sizes followed by all playable perfect picks.
                        Move playable_perfect_picking_moves[MAX_NUM_PLY_MOVE];
                        int nplayperf;
                        get_playable_perfect_picking_moves(g, playable_perfect_picking_moves, &nplayperf);
                        float unplayable_prob = pick_unplayable_domino_probability(g);
                        float pick_playable_score = 0, pick_unplayable_score = 0;
                        if(nplayperf > 0){
                            float child_p = branch_prob * (1.0f - unplayable_prob) / nplayperf;
                            for(int i = 0; i < nplayperf; i++){
                                perfect_pick(g, playable_perfect_picking_moves[i]);
                                int sf = 0;
                                pick_playable_score += expectiminimax(g, depth - 1, root_turn, child_p, eps, nodes, &sf);
                                *flags |= sf;
                                undo_perfect_pick(g, &post_absence);
                            }
                            pick_playable_score /= nplayperf;
                        }
                        if(unplayable_prob != 0){
                            Move pick_unplayable;
                            pick_unplayable.type = IMPERFECT_PICK;
                            pick_unplayable.imperfect_pick.count = 1;
                            imperfect_pick(g, pick_unplayable);
                            int sf = 0;
                            pick_unplayable_score = expectiminimax(g, depth - 1, root_turn, branch_prob * unplayable_prob, eps, nodes, &sf);
                            *flags |= sf;
                            undo_imperfect_pick(g, &post_absence);
                        }
                        *pass_score = unplayable_prob * pick_unplayable_score + (1.0f - unplayable_prob) * pick_playable_score;
                    }
                }
                undo_absence_event(g, anchor);
            }
        } else {
            pass(g);
            int sf = 0;
            *pass_score = expectiminimax(g, depth, root_turn, branch_prob, eps, nodes, &sf);
            *flags |= sf;
            undo_pass(g, anchor);
        }
    }
}

typedef struct {
    float score;
    int is_certain;
    int is_symmetric;
} ScoredMove;

float expected_score_from_sorted(const ScoredMove sorted[], int n, int liquid_size, int collapsing_size){
    float scores[MAX_NUM_PLY_MOVE];
    int seen_symmetric = 0;
    int uniq_len = 0;

    for(int i = 0; i < n; i++){
        if(sorted[i].is_symmetric){
            if(seen_symmetric)
                continue;
            seen_symmetric = 1;
        }
        scores[uniq_len] = sorted[i].score;
        if(sorted[i].is_certain || (liquid_size - uniq_len) == collapsing_size){
            uniq_len++;
            break;
        }
        uniq_len++;
    }

    float acc = scores[uniq_len - 1];
    for(int i = uniq_len - 2; i >= 0; i--){
        float prob_owned = (float) collapsing_size / (liquid_size - i);
        acc = prob_owned * scores[i] + (1.0f - prob_owned) * acc;
    }
    return acc;
}

void insert_sorted_move(ScoredMove sorted[], int *n, ScoredMove entry, int maximizing){
    int j = (*n)++;
    while(j > 0 && (maximizing ? (entry.score > sorted[j - 1].score) : (entry.score < sorted[j - 1].score))){
        sorted[j] = sorted[j - 1];
        j--;
    }
    sorted[j] = entry;
}

float expectiminimax(Game *g, int depth, int root_turn, float path_prob, float eps, int *nodes, int *out_flags){
    // --- Base cases: cancelled, game over, or horizon ---
    if(get_fallback()){
        *out_flags = 0;
        return 0;
    }
    (*nodes)++;
    if(over(g)){
        *out_flags = 0;
        return endgame_evaluation(g);
    }
    if(depth == 0){
        *out_flags = SEARCH_FLAG_HIT_HORIZON;
        return heuristic_evaluation(g);
    }

    // --- Transposition table probe ---
    int use_tt = (depth < 0 || depth >= TT_MIN_DEPTH);
    int tt_depth = (depth < 0 || depth > TT_MAX_DEPTH) ? TT_MAX_DEPTH : depth;
    uint32_t tt_index = 0;
    uint64_t tt_lock = 0;
    uint16_t quantized_prob = 0;
    if(use_tt){
        tt_hash(g, root_turn, &tt_index, &tt_lock);
        quantized_prob = tt_quantize_prob(path_prob);
        float hit_score;
        int hit_flags;
        if(tt_probe(tt_index, tt_lock, tt_depth, eps, quantized_prob, &hit_score, &hit_flags)){
            *out_flags = hit_flags;
            return hit_score;
        }
    }

    // --- Snapshot state and gather playable tiles ---
    int pc = g->pass_counter;
    Snake prev_snake = g->snake;
    Hands anchor = g->hands;
    float pass_score = 0, prob = 0, best_score;
    int flags = 0;

    uint32_t left_tiles, right_tiles;
    get_playable_tiles(g, &left_tiles, &right_tiles);
    uint32_t all_liquid = all_liquid_tiles(&anchor);
    uint32_t playable_mask = left_tiles | right_tiles;
    int cant_pass = (playable_mask & ~all_liquid) != 0;

    // --- Absence branch (pass / boneyard pick) ---
    if(!cant_pass){
        int num_moves = __builtin_popcount(playable_mask) + ((left_tiles & right_tiles) != 0);
        process_absence(g, &anchor, &pass_score, &prob, num_moves, depth, root_turn, path_prob, eps, nodes, &flags);
    }
    if(get_fallback()){
        *out_flags = 0;
        return 0;
    }
    if(!playable_mask){
        *out_flags = flags;
        if(use_tt)
            tt_store(tt_index, tt_lock, tt_depth, quantized_prob, pass_score, flags);
        return pass_score;
    }

    int maximizing = is_maximizing(g->turn);
    float play_prob = path_prob * (1.0f - prob);
    uint32_t player_liquid = liquid_mask(g->turn, &anchor);
    if(player_liquid == 0){
        // --- Solid hand: exact minimax over known playable tiles ---
        best_score = maximizing ? -FLT_MAX : FLT_MAX;

        // Left end
        uint32_t remaining = left_tiles;
        while(remaining){
            uint32_t bit = remaining & -remaining;
            int tile_id = __builtin_ctz(remaining);
            remaining ^= bit;
            play_tile(g, bit, LEFT, TILE_WEIGHT[tile_id] - prev_snake.left);
            int child_flags = 0;
            float score = expectiminimax(g, depth - 1, root_turn, play_prob, eps, nodes, &child_flags);
            flags |= child_flags;
            unplay_move(g, prev_snake, &anchor, pc);
            if(get_fallback()){
                *out_flags = 0;
                return 0;
            }
            best_score = maximizing ? max(best_score, score) : min(best_score, score);
        }

        // Right end
        remaining = right_tiles;
        while(remaining){
            uint32_t bit = remaining & -remaining;
            int tile_id = __builtin_ctz(remaining);
            remaining ^= bit;
            play_tile(g, bit, RIGHT, TILE_WEIGHT[tile_id] - prev_snake.right);
            int child_flags = 0;
            float score = expectiminimax(g, depth - 1, root_turn, play_prob, eps, nodes, &child_flags);
            flags |= child_flags;
            unplay_move(g, prev_snake, &anchor, pc);
            if(get_fallback()){
                *out_flags = 0;
                return 0;
            }
            best_score = maximizing ? max(best_score, score) : min(best_score, score);
        }
    } else {
        // --- Liquid hand: score all possibly-playable tiles, then weight by ownership prob ---
        uint32_t player_solid = solid_mask(g->turn, &anchor);
        int liquid_count = __builtin_popcount(player_liquid);
        int solid_count = __builtin_popcount(player_solid);
        int collapsing_size = anchor.hand_sizes[g->turn] - solid_count;
        float move_prob = play_prob * (float)collapsing_size / liquid_count;
        uint32_t symmetric_bit = (prev_snake.left != prev_snake.right) ? TILE_BIT[prev_snake.left][prev_snake.right] : 0;
        ScoredMove sorted[MAX_NUM_PLY_MOVE];
        int n = 0;

        // Left end
        uint32_t remaining = left_tiles;
        while(remaining){
            uint32_t bit = remaining & -remaining;
            int tile_id = __builtin_ctz(remaining);
            remaining ^= bit;
            play_tile(g, bit, LEFT, TILE_WEIGHT[tile_id] - prev_snake.left);
            int child_flags = 0;
            float score = expectiminimax(g, depth - 1, root_turn, move_prob, eps, nodes, &child_flags);
            flags |= child_flags;
            unplay_move(g, prev_snake, &anchor, pc);
            if(get_fallback()){
                *out_flags = 0;
                return 0;
            }
            ScoredMove entry = { score, (all_liquid & bit) == 0, bit == symmetric_bit };
            insert_sorted_move(sorted, &n, entry, maximizing);
        }

        // Right end
        remaining = right_tiles;
        while(remaining){
            uint32_t bit = remaining & -remaining;
            int tile_id = __builtin_ctz(remaining);
            remaining ^= bit;
            play_tile(g, bit, RIGHT, TILE_WEIGHT[tile_id] - prev_snake.right);
            int child_flags = 0;
            float score = expectiminimax(g, depth - 1, root_turn, move_prob, eps, nodes, &child_flags);
            flags |= child_flags;
            unplay_move(g, prev_snake, &anchor, pc);
            if(get_fallback()){
                *out_flags = 0;
                return 0;
            }
            ScoredMove entry = { score, (all_liquid & bit) == 0, bit == symmetric_bit };
            insert_sorted_move(sorted, &n, entry, maximizing);
        }

        best_score = expected_score_from_sorted(sorted, n, liquid_count, collapsing_size);
    }

    // --- Combine absence and play expectations ---
    float result = prob * pass_score + (1.0f - prob) * best_score;
    *out_flags = flags;
    if(use_tt)
        tt_store(tt_index, tt_lock, tt_depth, quantized_prob, result, flags);
    return result;
}

Move best_move(Game *g, Move moves[], float scores[], int n, int depth, int prune, int *nodes, int *pruned, int *hit_horizon){
    float dummy_scores[n];
    int dummy_nodes, dummy_pruned, dummy_hit_horizon;
    if(scores == NULL)
        scores = dummy_scores;
    if(nodes == NULL)
        nodes = &dummy_nodes;
    if(pruned == NULL)
        pruned = &dummy_pruned;
    if(hit_horizon == NULL)
        hit_horizon = &dummy_hit_horizon;
    Move best_move;
    int pc = g->pass_counter;
    int root_turn = g->turn;
    Snake prev_snake = g->snake;
    Hands anchor = g->hands;
    float best_score, score;
    int all_flags = 0;
    float search_eps = (depth < 0 || !prune) ? 0.0f : PROB_EPS;
    if(is_maximizing(root_turn)){
        best_score = -FLT_MAX;
        for(int i = 0; i < n; i++){
            play_move(g, moves[i]);
            int sf = 0;
            score = expectiminimax(g, depth - 1, root_turn, 1.0f, search_eps, nodes, &sf);
            all_flags |= sf;
            scores[i] = score;
            unplay_move(g, prev_snake, &anchor, pc);
            if(score > best_score){
                best_score = score;
                best_move = moves[i];
            }
        }
    } else {
        best_score = FLT_MAX;
        for(int i = 0; i < n; i++){
            play_move(g, moves[i]);
            int sf = 0;
            score = expectiminimax(g, depth - 1, root_turn, 1.0f, search_eps, nodes, &sf);
            all_flags |= sf;
            scores[i] = score;
            unplay_move(g, prev_snake, &anchor, pc);
            if(score < best_score){
                best_score = score;
                best_move = moves[i];
            }
        }
    }
    *pruned = (all_flags & SEARCH_FLAG_PRUNED) != 0;
    *hit_horizon = (all_flags & SEARCH_FLAG_HIT_HORIZON) != 0;
    return best_move;
}

#ifdef _WIN32
Move iterative_deepening(Game *g, Move moves[], int n){
    SetConsoleCtrlHandler((PHANDLER_ROUTINE)interrupt_search, TRUE);
    int depth = 1, nodes = 0, prune = 1, pruned = 0, hit_horizon = 0;
    float scores[n];
    Move last_best = moves[0];
    int have_last_best = 0;
    for(;;){
        nodes = 0;
        Move best = best_move(g, moves, scores, n, depth, prune, &nodes, &pruned, &hit_horizon);
        if(get_fallback())
            break;
        last_best = best;
        have_last_best = 1;
        for(int i = 0; i < n; i++)
            printf("score of move [%d|%d] %d: %f\n", moves[i].play.left, moves[i].play.right, moves[i].type, scores[i]);
        printf("depth: %d, best move = [%d|%d] %d, nodes: %d\n", depth, last_best.play.left, last_best.play.right, last_best.type, nodes);
        if(!pruned && !hit_horizon)
            break;
        if(pruned && !hit_horizon)
            prune = 0;
        depth++;
    }
    reset_fallback();
    if(have_last_best)
        printf("best move: [%d|%d] %d\n", last_best.play.left, last_best.play.right, last_best.type);
    return last_best;
}
#endif