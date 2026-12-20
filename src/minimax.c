#include "minimax.h"
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

// Bitmask flags reported internally by process_absence/expectiminimax.
#define SEARCH_FLAG_HIT_HORIZON (1 << 0) // depth == 0 reached
#define SEARCH_FLAG_PRUNED (1 << 1)      // pick_loss_evaluation used

// Below this root-score probability, rare pick branches are estimated with pick_loss_evaluation instead of expanded.
#define PROB_EPS 0.03f

// 2-way associative, 16-byte/entry transposition table (65,536 buckets * 32 B = 2.0 MB, L3-friendly).
// Both slots of a bucket share half a 64-byte cache line (slot[0]: exact/deep preferred, slot[1]: always-replace).
#define TT_BITS 16
#define TT_NUM_BUCKETS (1u << TT_BITS)
#define TT_MASK (TT_NUM_BUCKETS - 1u)
#define TT_MIN_D 2

#define TT_FLAG_VALID       (1u << 0)
#define TT_FLAG_EXACT_TERM  (1u << 1) // unpruned & !hit_horizon -> exact at all depths and path_probs
#define TT_FLAG_PRUNED      (1u << 2)
#define TT_FLAG_HIT_HORIZON (1u << 3)

typedef struct {
    uint64_t k0;
    uint64_t k1;
} StateKey;

typedef struct {
    uint64_t lock;
    float score;
    uint16_t pp16;
    int8_t depth;
    uint8_t flags;
} TTEntry;

typedef struct {
    TTEntry slot[2];
} TTBucket;

static TTBucket g_tt[TT_NUM_BUCKETS];

static inline StateKey tt_pack_state(const Game *g, int root_turn) {
    const int (*o)[PIPS] = g->hands.ownership;
    uint64_t k0 =
        ((uint64_t)(o[0][0] & 7) <<  0) |
        ((uint64_t)(o[1][0] & 7) <<  3) | ((uint64_t)(o[1][1] & 7) <<  6) |
        ((uint64_t)(o[2][0] & 7) <<  9) | ((uint64_t)(o[2][1] & 7) << 12) | ((uint64_t)(o[2][2] & 7) << 15) |
        ((uint64_t)(o[3][0] & 7) << 18) | ((uint64_t)(o[3][1] & 7) << 21) | ((uint64_t)(o[3][2] & 7) << 24) | ((uint64_t)(o[3][3] & 7) << 27) |
        ((uint64_t)(o[4][0] & 7) << 30) | ((uint64_t)(o[4][1] & 7) << 33) | ((uint64_t)(o[4][2] & 7) << 36) | ((uint64_t)(o[4][3] & 7) << 39) | ((uint64_t)(o[4][4] & 7) << 42) |
        ((uint64_t)(o[5][0] & 7) << 45) | ((uint64_t)(o[5][1] & 7) << 48) | ((uint64_t)(o[5][2] & 7) << 51) | ((uint64_t)(o[5][3] & 7) << 54) | ((uint64_t)(o[5][4] & 7) << 57) | ((uint64_t)(o[5][5] & 7) << 60);
    uint64_t k1 =
        ((uint64_t)(o[6][0] & 7) <<  0) | ((uint64_t)(o[6][1] & 7) <<  3) | ((uint64_t)(o[6][2] & 7) <<  6) | ((uint64_t)(o[6][3] & 7) <<  9) |
        ((uint64_t)(o[6][4] & 7) << 12) | ((uint64_t)(o[6][5] & 7) << 15) | ((uint64_t)(o[6][6] & 7) << 18);
    int empty = (g->snake.head == NULL);
    int l = empty ? 0 : g->snake.tail->domino.left;
    int r = empty ? 0 : g->snake.head->domino.right;
    if (!empty && l > r) { int t = l; l = r; r = t; }
    uint64_t meta = (uint64_t)(g->hands.hand_sizes[0] & 31)
        | ((uint64_t)(g->hands.hand_sizes[1] & 31) << 5)
        | ((uint64_t)(g->hands.hand_sizes[2] & 31) << 10)
        | ((uint64_t)(l & 7) << 15)
        | ((uint64_t)(r & 7) << 18)
        | ((uint64_t)(empty & 1) << 21)
        | ((uint64_t)(g->turn & 1) << 22)
        | ((uint64_t)(g->pass_counter & 3) << 23)
        | ((uint64_t)(root_turn & 1) << 25);
    k1 |= (meta << 21);
    return (StateKey){ k0, k1 };
}

static inline uint64_t tt_mix64(uint64_t x) {
    x ^= x >> 30;
    x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27;
    x *= 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

static inline uint32_t tt_index(StateKey k) {
    return (uint32_t)(tt_mix64(k.k0 * 0x9e3779b97f4a7c15ULL ^ (k.k1 * 0xbf58476d1ce4e5b9ULL)) & TT_MASK);
}

static inline uint64_t tt_lock(StateKey k) {
    return tt_mix64((k.k0 ^ 0x517cc1b727220a95ULL) * 0x94d049bb133111ebULL ^ (k.k1 * 0x9e3779b97f4a7c15ULL));
}

static inline uint16_t tt_quantize_pp(float pp) {
    if (pp <= 0.0f) return 0;
    if (pp >= 1.0f) return 65535u;
    return (uint16_t)(pp * 65535.0f);
}

static inline int tt_probe(uint32_t idx, uint64_t lock, int tt_depth, float eps, uint16_t qpp, float *out_score, int *out_flags) {
    const TTBucket *b = &g_tt[idx];
    for (int s = 0; s < 2; s++) {
        const TTEntry *e = &b->slot[s];
        uint8_t f = e->flags;
        if (!(f & TT_FLAG_VALID) || e->lock != lock)
            continue;
        if (f & TT_FLAG_EXACT_TERM) {
            *out_score = e->score;
            *out_flags = 0;
            return 1;
        }
        if ((int)e->depth == tt_depth) {
            if (!(f & TT_FLAG_PRUNED)) {
                *out_score = e->score;
                *out_flags = (f & TT_FLAG_HIT_HORIZON) ? SEARCH_FLAG_HIT_HORIZON : 0;
                return 1;
            }
            // Pruned entries are sound to reuse when pruning is active and stored path_prob >= current path_prob.
            if (eps > 0.0f && qpp <= e->pp16) {
                *out_score = e->score;
                *out_flags = SEARCH_FLAG_PRUNED | ((f & TT_FLAG_HIT_HORIZON) ? SEARCH_FLAG_HIT_HORIZON : 0);
                return 1;
            }
        }
    }
    return 0;
}

static inline void tt_store(uint32_t idx, uint64_t lock, int tt_depth, uint16_t qpp, float score, int flags) {
    uint8_t tf = TT_FLAG_VALID
        | ((flags == 0) ? TT_FLAG_EXACT_TERM : 0u)
        | ((flags & SEARCH_FLAG_PRUNED) ? TT_FLAG_PRUNED : 0u)
        | ((flags & SEARCH_FLAG_HIT_HORIZON) ? TT_FLAG_HIT_HORIZON : 0u);
    int8_t d8 = (tt_depth > 120) ? 120 : (int8_t)tt_depth;
    TTBucket *b = &g_tt[idx];
    for (int s = 0; s < 2; s++) {
        TTEntry *e = &b->slot[s];
        if ((e->flags & TT_FLAG_VALID) && e->lock == lock) {
            if (e->flags & TT_FLAG_EXACT_TERM)
                return;
            if ((tf & TT_FLAG_EXACT_TERM) || d8 > e->depth ||
                (d8 == e->depth && (!(tf & TT_FLAG_PRUNED) || qpp > e->pp16))) {
                e->score = score;
                e->pp16 = qpp;
                e->depth = d8;
                e->flags = tf;
            }
            return;
        }
    }
    TTEntry *s0 = &b->slot[0];
    if (!(s0->flags & TT_FLAG_VALID) ||
        ((tf & TT_FLAG_EXACT_TERM) && !(s0->flags & TT_FLAG_EXACT_TERM)) ||
        (!(s0->flags & TT_FLAG_EXACT_TERM) && d8 >= s0->depth)) {
        if (s0->flags & TT_FLAG_VALID)
            b->slot[1] = *s0;
        s0->lock = lock;
        s0->score = score;
        s0->pp16 = qpp;
        s0->depth = d8;
        s0->flags = tf;
    } else {
        TTEntry *s1 = &b->slot[1];
        s1->lock = lock;
        s1->score = score;
        s1->pp16 = qpp;
        s1->depth = d8;
        s1->flags = tf;
    }
}

float expectiminimax(Game *g, int depth, int root_turn, float path_prob, float eps, int *nodes, int *out_flags);

volatile _Atomic int32_t FALLBACK = 0;

KEEPALIVE
volatile uintptr_t get_fallback_ptr(){
    return (uintptr_t)&FALLBACK;
}

KEEPALIVE
int get_fallback(){
    return atomic_load_explicit(&FALLBACK, memory_order_relaxed);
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
    int left = g->snake.tail->domino.left;
    int right = g->snake.head->domino.right;

    int n_solid = 0, w_solid = 0;   // count and pip weight of solid playable boneyard dominoes
    int n_liquid = 0, w_liquid = 0; // count and pip weight of liquid playable boneyard dominoes

    for(int pip = 0; pip < PIPS; pip++){ // scan tiles matching the left end
        if(sole_possession(BONEYARD, &g->hands, left, pip)){
            n_solid++;
            w_solid += left + pip;
        } else if(possible_possession(BONEYARD, &g->hands, left, pip)){
            n_liquid++;
            w_liquid += left + pip;
        }
    }
    if(left != right){ // scan tiles matching the right end
        for(int pip = 0; pip < PIPS; pip++){
            if(pip == left)
                continue; // [left|right] was already counted in the left-end loop
            if(sole_possession(BONEYARD, &g->hands, right, pip)){
                n_solid++;
                w_solid += right + pip;
            } else if(possible_possession(BONEYARD, &g->hands, right, pip)){
                n_liquid++;
                w_liquid += right + pip;
            }
        }
    }

    float n_playable = n_solid;
    float w_playable = w_solid;
    int possible_liquid = g->hands.liquid_groups[BONEYARD].size; // dominoes that could be in the boneyard
    int actual_liquid = g->hands.hand_sizes[BONEYARD] - g->hands.solid_groups[BONEYARD].size; // how many of them are actually in the boneyard
    if(possible_liquid > 0 && actual_liquid > 0){
        float prob = (float) actual_liquid / possible_liquid; // probability a particular liquid domino is in the boneyard
        n_playable += n_liquid * prob;
        w_playable += w_liquid * prob;
    }

    // negative hypergeometric: (U / (n_playable + 1)) * (unplayable_weight / U) -> U cancels
    float pick_loss = (weight(&g->hands, BONEYARD) - w_playable) / (n_playable + 1.0f);
    int sign = (g->turn == 0) ? 1 : -1;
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

    int use_tt = (depth < 0 || depth >= TT_MIN_D);
    int tt_depth = (depth < 0) ? 120 : depth;
    uint32_t idx = 0;
    uint64_t lock = 0;
    uint16_t qpp = 0;
    if(use_tt){
        StateKey key = tt_pack_state(g, root_turn);
        idx = tt_index(key);
        lock = tt_lock(key);
        qpp = tt_quantize_pp(path_prob);
        float hit_score;
        int hit_flags;
        if(tt_probe(idx, lock, tt_depth, eps, qpp, &hit_score, &hit_flags)){
            *out_flags = hit_flags;
            return hit_score;
        }
    }

    int n, cant_pass, pc = g->pass_counter;
    Move moves[MAX_NUM_PLY_MOVE];
    Hands anchor = g->hands;
    float pass_score = 0, prob = 0, best_score;
    int flags = 0;
    get_playing_moves(g, moves, &n, &cant_pass);
    if(!cant_pass){
        process_absence(g, &anchor, &pass_score, &prob, n, depth, root_turn, path_prob, eps, nodes, &flags);
    }
    if(get_fallback()){
        *out_flags = 0;
        return 0;
    }
    if(n == 0){
        *out_flags = flags;
        if(use_tt)
            tt_store(idx, lock, tt_depth, qpp, pass_score, flags);
        return pass_score;
    }
    int maximizing = g->turn != 0;
    float play_prob = path_prob * (1.0f - prob);
    if(hand_is_solid(g->turn, &g->hands)){
        best_score = maximizing ? -FLT_MAX : FLT_MAX;
        for(int i = 0; i < n; i++){
            play_move(g, moves[i]);
            int sf = 0;
            float score = expectiminimax(g, depth - 1, root_turn, play_prob, eps, nodes, &sf);
            flags |= sf;
            unplay_move(g, moves[i], &anchor, pc);
            if(get_fallback()){
                *out_flags = 0;
                return 0;
            }
            best_score = maximizing ? max(best_score, score) : min(best_score, score);
        }
    } else {
        int liquid_size = g->hands.liquid_groups[g->turn].size;
        int collapsing_size = g->hands.hand_sizes[g->turn] - g->hands.solid_groups[g->turn].size;
        float move_prob = play_prob * (float)collapsing_size / liquid_size;
        ScoredMove sorted[MAX_NUM_PLY_MOVE];
        for(int i = 0; i < n; i++){
            play_move(g, moves[i]);
            int sf = 0;
            float score = expectiminimax(g, depth - 1, root_turn, move_prob, eps, nodes, &sf);
            flags |= sf;
            unplay_move(g, moves[i], &anchor, pc);
            if(get_fallback()){
                *out_flags = 0;
                return 0;
            }
            ScoredMove entry = {
                .score = score,
                .is_certain = certain(&g->hands, moves[i].play.left, moves[i].play.right),
                .is_symmetric = symmetric_non_double_move(&g->snake, moves[i]),
            };
            int j = i;
            while(j > 0 && (maximizing ? (entry.score > sorted[j - 1].score) : (entry.score < sorted[j - 1].score))){
                sorted[j] = sorted[j - 1];
                j--;
            }
            sorted[j] = entry;
        }
        best_score = expected_score_from_sorted(sorted, n, liquid_size, collapsing_size);
    }
    float res = prob * pass_score + (1.0f - prob) * best_score;
    *out_flags = flags;
    if(use_tt)
        tt_store(idx, lock, tt_depth, qpp, res, flags);
    return res;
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
