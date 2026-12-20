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
    uint32_t multi = hands_multi(&g->hands);
    int w0 = (int)weight_with_multi(&g->hands, 0, multi);
    int w1 = (int)weight_with_multi(&g->hands, 1, multi);
    return (float)(w0 * (w0 > w1) - w1 * (w1 > w0));
}

float heuristic_evaluation(Game *g){
    uint32_t multi = hands_multi(&g->hands);
    return weight_with_multi(&g->hands, 0, multi) - weight_with_multi(&g->hands, 1, multi);
}

float pick_loss_evaluation(Game *g){ // estimated eval after g->turn picks from the boneyard until hitting a playable tile
    uint32_t play_mask = PIP_MASK[g->snake.left] | PIP_MASK[g->snake.right];
    uint32_t multi = hands_multi(&g->hands);
    uint32_t by = g->hands.poss[BONEYARD];
    uint32_t by_sol = by & ~multi;
    uint32_t by_liq = by & multi;
    uint32_t play_sol_pw = mask_pw(by_sol & play_mask);
    float n_playable = (float)(play_sol_pw >> 8);
    float w_playable = (float)(play_sol_pw & 0xFFu);
    int possible_liquid = popcnt28(by_liq);
    int actual_liquid = (int)g->hands.hand_sizes[BONEYARD] - popcnt28(by_sol);
    if(possible_liquid > 0 && actual_liquid > 0){
        float prob = (float)actual_liquid / possible_liquid;
        uint32_t play_liq_pw = mask_pw(by_liq & play_mask);
        n_playable += (float)(play_liq_pw >> 8) * prob;
        w_playable += (float)(play_liq_pw & 0xFFu) * prob;
    }

    // negative hypergeometric: (U / (n_playable + 1)) * (unplayable_weight / U) -> U cancels
    float pick_loss = (weight_with_multi(&g->hands, BONEYARD, multi) - w_playable) / (n_playable + 1.0f);
    int sign = (g->turn == 0) ? 1 : -1;
    return (weight_with_multi(&g->hands, 0, multi) - weight_with_multi(&g->hands, 1, multi)) + sign * pick_loss;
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

static inline void search_play_bit(Game *g, uint32_t bit, uint32_t multi, int is_right, int new_end) {
    if (is_right)
        g->snake.right = (int8_t)new_end;
    else
        g->snake.left = (int8_t)new_end;
    uint32_t keep = ~bit;
    g->hands.poss[0] &= keep;
    g->hands.poss[1] &= keep;
    g->hands.poss[2] &= keep;
    g->hands.hand_sizes[g->turn]--;
    if (multi & bit)
        emit_collapse(&g->hands);
    g->turn ^= 1;
    g->pass_counter = 0;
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
    Snake prev_snake = g->snake;
    float pass_score = 0, prob = 0, best_score;
    int flags = 0;

    int left = prev_snake.left;
    int right = prev_snake.right;
    uint32_t pmask = anchor.poss[g->turn];
    uint32_t multi = hands_multi(&anchor);
    uint32_t lm = pmask & PIP_MASK[left];
    uint32_t rm = (left != right) ? (pmask & PIP_MASK[right]) : 0u;
    uint32_t play_union = lm | rm;
    int cant_pass = (play_union & ~multi) != 0;

    if(!cant_pass){
        int n_distinct = play_union ? popcnt28(play_union) : 0;
        // Pass n_distinct directly (process_absence calls pass_probability_from_num_moves, which subtracts dup;
        // add dup back or pass n_total so process_absence sees the exact same n).
        int n_total = n_distinct + ((lm & rm) != 0);
        process_absence(g, &anchor, &pass_score, &prob, n_total, depth, root_turn, path_prob, eps, nodes, &flags);
    }
    if(get_fallback()){
        *out_flags = 0;
        return 0;
    }
    if(!play_union){
        *out_flags = flags;
        return pass_score;
    }

    int maximizing = g->turn != 0;
    float play_prob = path_prob * (1.0f - prob);
    uint32_t turn_liq = pmask & multi;
    if(turn_liq == 0){
        best_score = maximizing ? -FLT_MAX : FLT_MAX;
        uint32_t m = lm;
        while(m){
            uint32_t bit = m & -m;
            int id = __builtin_ctz(m);
            m ^= bit;
            search_play_bit(g, bit, multi, 0, TILE_WEIGHT[id] - left);
            int sf = 0;
            float score = expectiminimax(g, depth - 1, root_turn, play_prob, eps, nodes, &sf);
            flags |= sf;
            unplay_move(g, prev_snake, &anchor, pc);
            if(get_fallback()){
                *out_flags = 0;
                return 0;
            }
            best_score = maximizing ? max(best_score, score) : min(best_score, score);
        }
        m = rm;
        while(m){
            uint32_t bit = m & -m;
            int id = __builtin_ctz(m);
            m ^= bit;
            search_play_bit(g, bit, multi, 1, TILE_WEIGHT[id] - right);
            int sf = 0;
            float score = expectiminimax(g, depth - 1, root_turn, play_prob, eps, nodes, &sf);
            flags |= sf;
            unplay_move(g, prev_snake, &anchor, pc);
            if(get_fallback()){
                *out_flags = 0;
                return 0;
            }
            best_score = maximizing ? max(best_score, score) : min(best_score, score);
        }
    } else {
        uint32_t turn_sol = pmask & ~multi;
        int liq_sz = popcnt28(turn_liq);
        int sol_sz = turn_sol ? popcnt28(turn_sol) : 0;
        int collapsing_size = (int)anchor.hand_sizes[g->turn] - sol_sz;
        float move_prob = play_prob * (float)collapsing_size / liq_sz;
        uint32_t sym_bit = (left != right) ? TILE_BIT[left][right] : 0u;
        ScoredMove sorted[MAX_NUM_PLY_MOVE];
        int n = 0;
        uint32_t m = lm;
        while(m){
            uint32_t bit = m & -m;
            int id = __builtin_ctz(m);
            m ^= bit;
            search_play_bit(g, bit, multi, 0, TILE_WEIGHT[id] - left);
            int sf = 0;
            float score = expectiminimax(g, depth - 1, root_turn, move_prob, eps, nodes, &sf);
            flags |= sf;
            unplay_move(g, prev_snake, &anchor, pc);
            if(get_fallback()){
                *out_flags = 0;
                return 0;
            }
            ScoredMove entry = {
                .score = score,
                .is_certain = (multi & bit) == 0,
                .is_symmetric = (bit == sym_bit),
            };
            int j = n++;
            while(j > 0 && (maximizing ? (entry.score > sorted[j - 1].score) : (entry.score < sorted[j - 1].score))){
                sorted[j] = sorted[j - 1];
                j--;
            }
            sorted[j] = entry;
        }
        m = rm;
        while(m){
            uint32_t bit = m & -m;
            int id = __builtin_ctz(m);
            m ^= bit;
            search_play_bit(g, bit, multi, 1, TILE_WEIGHT[id] - right);
            int sf = 0;
            float score = expectiminimax(g, depth - 1, root_turn, move_prob, eps, nodes, &sf);
            flags |= sf;
            unplay_move(g, prev_snake, &anchor, pc);
            if(get_fallback()){
                *out_flags = 0;
                return 0;
            }
            ScoredMove entry = {
                .score = score,
                .is_certain = (multi & bit) == 0,
                .is_symmetric = (bit == sym_bit),
            };
            int j = n++;
            while(j > 0 && (maximizing ? (entry.score > sorted[j - 1].score) : (entry.score < sorted[j - 1].score))){
                sorted[j] = sorted[j - 1];
                j--;
            }
            sorted[j] = entry;
        }
        best_score = expected_score_from_sorted(sorted, n, liq_sz, collapsing_size);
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
    Snake prev_snake = g->snake;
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