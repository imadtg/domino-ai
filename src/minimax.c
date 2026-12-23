#include "minimax.h"
#include <stdatomic.h>
#include <stdint.h>

// Bitmask flags reported internally by process_absence/expectiminimax.
#define SEARCH_FLAG_HIT_HORIZON (1 << 0) // depth == 0 reached
#define SEARCH_FLAG_PRUNED (1 << 1)      // pick_loss_evaluation used

// Below this root-score probability, rare pick branches are estimated with pick_loss_evaluation instead of expanded.
#define PROB_EPS 0.03f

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

float endgame_evaluation(Game *g){
    uint32_t all_liquid = all_liquid_tiles(&g->hands);
    int weights[NP] = {0};
    for(int i = 0; i < NP; i++) {
        weights[i] = weight_with_liquid(&g->hands, i, all_liquid);
    }
    return weights[0] * (weights[0] > weights[1]) - weights[1] * (weights[1] > weights[0]);
}

float heuristic_evaluation(Game *g){
    uint32_t all_liquid = all_liquid_tiles(&g->hands);
    return weight_with_liquid(&g->hands, 0, all_liquid) - weight_with_liquid(&g->hands, 1, all_liquid);
}

float pick_loss_evaluation(Game *g){ // estimated eval after g->turn picks from the boneyard until hitting a playable tile
    uint32_t play_mask = snake_play_mask(&g->snake);
    uint32_t all_liquid = all_liquid_tiles(&g->hands);
    uint32_t boneyard_solid = solid_mask(BONEYARD, &g->hands, all_liquid);
    uint32_t boneyard_liquid = liquid_mask(BONEYARD, &g->hands, all_liquid);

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
    float pick_loss = (weight_with_liquid(&g->hands, BONEYARD, all_liquid) - w_playable) / (n_playable + 1.0f);
    int sign = (g->turn == 0) ? 1 : -1;
    return (weight_with_liquid(&g->hands, 0, all_liquid) - weight_with_liquid(&g->hands, 1, all_liquid)) + sign * pick_loss;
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
                        float unplayable_prob = pick_unplayable_domino_probability_from_moves(g, playable_perfect_picking_moves, nplayperf);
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

static float expected_score_from_sorted(const ScoredMove sorted[], int n, int liquid_size, int collapsing_size){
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

static inline void search_play_tile(Game *g, uint32_t bit, uint32_t all_liquid, int *snake_end, int new_end){
    *snake_end = new_end;
    clear_tile_bit(&g->hands, bit);
    g->hands.hand_sizes[g->turn]--;
    if(all_liquid & bit)
        emit_collapse(&g->hands);
    g->turn = (int)((unsigned)(g->turn + 1) % NP);
    g->pass_counter = 0;
}

static inline void search_unplay_tile(Game *g, int prev_left, int prev_right, Hands *prev, int prev_pc){
    g->snake.left = prev_left;
    g->snake.right = prev_right;
    g->turn = (int)((unsigned)(g->turn + NP - 1) % NP);
    g->hands = *prev;
    g->pass_counter = prev_pc;
}

float expectiminimax(Game *g, int depth, int root_turn, float path_prob, float eps, int *nodes, int *out_flags){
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
    int pc = g->pass_counter;
    Hands anchor = g->hands;
    int left = g->snake.left;
    int right = g->snake.right;
    float pass_score = 0, prob = 0, best_score;
    int flags = 0;

    uint32_t hand_mask = anchor.possible[g->turn];
    uint32_t all_liquid = all_liquid_tiles(&anchor);
    uint32_t side_masks[2] = {
        hand_mask & PIP_MASK[left],
        (left != right) ? (hand_mask & PIP_MASK[right]) : 0u,
    };
    int side_ends[2] = { left, right };
    uint32_t playable_mask = side_masks[0] | side_masks[1];
    int cant_pass = (playable_mask & ~all_liquid) != 0;

    if(!cant_pass){
        int num_moves = (playable_mask ? __builtin_popcount(playable_mask) : 0) + ((side_masks[0] & side_masks[1]) != 0);
        process_absence(g, &anchor, &pass_score, &prob, num_moves, depth, root_turn, path_prob, eps, nodes, &flags);
    }
    if(get_fallback()){
        *out_flags = 0;
        return 0;
    }
    if(!playable_mask){
        *out_flags = flags;
        return pass_score;
    }

    int maximizing = g->turn != 0;
    float play_prob = path_prob * (1.0f - prob);
    uint32_t player_liquid = liquid_mask(g->turn, &anchor, all_liquid);
    if(player_liquid == 0){
        best_score = maximizing ? -FLT_MAX : FLT_MAX;
        for(int side = 0; side < 2; side++){
            uint32_t remaining = side_masks[side];
            int *snake_end = side ? &g->snake.right : &g->snake.left;
            int end_pip = side_ends[side];
            while(remaining){
                uint32_t bit = remaining & -remaining;
                int tile_id = __builtin_ctz(remaining);
                remaining ^= bit;
                search_play_tile(g, bit, all_liquid, snake_end, TILE_WEIGHT[tile_id] - end_pip);
                int child_flags = 0;
                float score = expectiminimax(g, depth - 1, root_turn, play_prob, eps, nodes, &child_flags);
                flags |= child_flags;
                search_unplay_tile(g, left, right, &anchor, pc);
                if(get_fallback()){
                    *out_flags = 0;
                    return 0;
                }
                best_score = maximizing ? max(best_score, score) : min(best_score, score);
            }
        }
    } else {
        uint32_t player_solid = solid_mask(g->turn, &anchor, all_liquid);
        int liquid_count = __builtin_popcount(player_liquid);
        int solid_count = player_solid ? __builtin_popcount(player_solid) : 0;
        int collapsing_size = anchor.hand_sizes[g->turn] - solid_count;
        float move_prob = play_prob * (float)collapsing_size / liquid_count;
        uint32_t symmetric_bit = (left != right) ? TILE_BIT[left][right] : 0u;
        ScoredMove sorted[MAX_NUM_PLY_MOVE];
        int n = 0;
        for(int side = 0; side < 2; side++){
            uint32_t remaining = side_masks[side];
            int *snake_end = side ? &g->snake.right : &g->snake.left;
            int end_pip = side_ends[side];
            while(remaining){
                uint32_t bit = remaining & -remaining;
                int tile_id = __builtin_ctz(remaining);
                remaining ^= bit;
                search_play_tile(g, bit, all_liquid, snake_end, TILE_WEIGHT[tile_id] - end_pip);
                int child_flags = 0;
                float score = expectiminimax(g, depth - 1, root_turn, move_prob, eps, nodes, &child_flags);
                flags |= child_flags;
                search_unplay_tile(g, left, right, &anchor, pc);
                if(get_fallback()){
                    *out_flags = 0;
                    return 0;
                }
                ScoredMove entry = {
                    .score = score,
                    .is_certain = (all_liquid & bit) == 0,
                    .is_symmetric = (bit == symmetric_bit),
                };
                int j = n++;
                while(j > 0 && (maximizing ? (entry.score > sorted[j - 1].score) : (entry.score < sorted[j - 1].score))){
                    sorted[j] = sorted[j - 1];
                    j--;
                }
                sorted[j] = entry;
            }
        }
        best_score = expected_score_from_sorted(sorted, n, liquid_count, collapsing_size);
    }
    *out_flags = flags;
    return prob * pass_score + (1.0f - prob) * best_score;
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
    Hands anchor = g->hands;
    float best_score, score;
    int all_flags = 0;
    float search_eps = (depth < 0 || !prune) ? 0.0f : PROB_EPS;
    if(root_turn){
        best_score = -FLT_MAX;
        for(int i = 0; i < n; i++){
            play_move(g, moves[i]);
            int sf = 0;
            score = expectiminimax(g, depth - 1, root_turn, 1.0f, search_eps, nodes, &sf);
            all_flags |= sf;
            scores[i] = score;
            unplay_move(g, moves[i], &anchor, pc);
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
            unplay_move(g, moves[i], &anchor, pc);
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