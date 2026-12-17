#include "minimax.h"
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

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

// Below this root-score probability, rare pick branches are estimated with pick_loss_evaluation instead of expanded.
#define PROB_EPS 0.03f

// Direct-mapped transposition table. Only exact game-theoretic solves and clean
// horizon results (no pruned/aborted leaves) are cached; pruned values depend on
// the path probability and pruning threshold and are never stored.
#define TT_BITS 17
#define TT_SIZE (1u << TT_BITS)
#define TT_MASK (TT_SIZE - 1u)
#define TT_MIN_D 2

#define TT_FLAG_EXACT (1u << 0)   // fully solved to game end, independent of depth
#define TT_FLAG_HORIZON (1u << 1) // clean depth-limited result

typedef struct {
    uint64_t key;
    float score;
    int8_t depth;
    uint8_t flags; // 0 = empty, otherwise TT_FLAG_*
    uint8_t gen;
    uint8_t pp; // upper path_prob bucket for clean entries
} TTEntry;
_Static_assert(sizeof(TTEntry) == 16, "TTEntry must be 16 bytes");

static TTEntry g_tt[TT_SIZE];
static uint8_t g_gen = 1;

static void tt_next_search(void){
    g_gen++;
    if(g_gen == 0){
        memset(g_tt, 0, sizeof(g_tt));
        g_gen = 1;
    }
}

static inline uint64_t tt_state_hash(const Game *g, int root_turn){
    typedef uint64_t __attribute__((may_alias)) u64a;
    const u64a *p = (const u64a *)(const void *)g->hands.ownership;
    uint64_t a = 0x243f6a8885a308d3ULL;
    uint64_t b = 0x13198a2e03707344ULL;
    uint64_t c = 0xa4093822299f31d0ULL;
    for(int i = 0; i < 8; i++){
        a = (a ^ p[i]) * 0x9e3779b97f4a7c15ULL;
        b = (b ^ p[i + 8]) * 0xbf58476d1ce4e5b9ULL;
        c = (c ^ p[i + 16]) * 0x94d049bb133111ebULL;
    }
    // p[0..23] covers 48 of the 49 ownership entries; hash the last one explicitly.
    a = (a ^ (uint64_t)(uint32_t)g->hands.ownership[6][6]) * 0x9e3779b97f4a7c15ULL;
    int empty = (g->snake.head == NULL);
    int l = empty ? 0 : g->snake.tail->domino.left;
    int r = empty ? 0 : g->snake.head->domino.right;
    if(!empty && l > r){ int t = l; l = r; r = t; }
    uint64_t meta = (uint64_t)(g->hands.hand_sizes[0] & 31)
        | ((uint64_t)(g->hands.hand_sizes[1] & 31) << 5)
        | ((uint64_t)(g->hands.hand_sizes[2] & 31) << 10)
        | ((uint64_t)(l & 7) << 15)
        | ((uint64_t)(r & 7) << 18)
        | ((uint64_t)(empty & 1) << 21)
        | ((uint64_t)(g->turn & 1) << 22)
        | ((uint64_t)(g->pass_counter & 3) << 23)
        | ((uint64_t)(root_turn & 1) << 25);
    uint64_t h = a ^ (b >> 17) ^ (c << 23);
    h ^= meta * 0xbf58476d1ce4e5b9ULL;
    h ^= h >> 30;
    h *= 0xbf58476d1ce4e5b9ULL;
    h ^= h >> 27;
    h *= 0x94d049bb133111ebULL;
    return h ^ (h >> 31);
}

static inline uint8_t tt_path_prob_bucket(float path_prob){
    uint32_t bits;
    memcpy(&bits, &path_prob, sizeof(bits));
    return (uint8_t)(bits >> 22);
}

static inline void tt_store(TTEntry *e, uint64_t key, int depth, int search_flags, float score, uint8_t pp){
    if(!e || (search_flags & (SEARCH_FLAG_PRUNED | SEARCH_FLAG_ABORTED)))
        return;
    uint8_t tf = (search_flags == 0) ? TT_FLAG_EXACT : TT_FLAG_HORIZON;
    if((e->flags & TT_FLAG_EXACT) && !(tf & TT_FLAG_EXACT))
        return; // never replace an exact solve with a depth-limited one
    if((tf & TT_FLAG_EXACT) || !e->flags || e->gen != g_gen || e->depth <= depth){
        e->key = key;
        e->score = score;
        e->depth = (int8_t)depth;
        e->flags = tf;
        e->gen = g_gen;
        e->pp = pp;
    }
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
        *out_flags = SEARCH_FLAG_ABORTED;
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
    uint64_t tt_key = 0;
    TTEntry *tt_e = NULL;
    uint8_t tt_pp = 0;
    if(depth >= TT_MIN_D){
        tt_key = tt_state_hash(g, root_turn);
        tt_e = &g_tt[(uint32_t)tt_key & TT_MASK];
        tt_pp = tt_path_prob_bucket(path_prob);
        if(tt_e->flags && tt_e->key == tt_key){
            if(tt_e->flags & TT_FLAG_EXACT){
                // A full solve reaches game end with no pruned or horizon leaves, so its value does not depend on depth or path_prob.
                *out_flags = 0;
                return tt_e->score;
            }
            if((tt_e->flags & TT_FLAG_HORIZON) && tt_e->gen == g_gen && tt_e->depth == depth && tt_pp > tt_e->pp){
                // Reuse a clean depth-limited result only when the larger path probability cannot create a new prune.
                *out_flags = SEARCH_FLAG_HIT_HORIZON;
                return tt_e->score;
            }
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
        *out_flags = SEARCH_FLAG_ABORTED;
        return 0;
    }
    if(n == 0){
        *out_flags = flags;
        tt_store(tt_e, tt_key, depth, flags, pass_score, tt_pp);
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
                *out_flags = SEARCH_FLAG_ABORTED;
                return 0;
            }
            best_score = maximizing ? max(best_score, score) : min(best_score, score);
        }
    } else {
        int liq = g->hands.liquid_groups[g->turn].size;
        int col = g->hands.hand_sizes[g->turn] - g->hands.solid_groups[g->turn].size;
        float move_prob = (liq > 0) ? (play_prob * ((float)col / liq)) : play_prob;
        ScoredMove sorted[MAX_NUM_PLY_MOVE];
        for(int i = 0; i < n; i++){
            play_move(g, moves[i]);
            int sf = 0;
            float score = expectiminimax(g, depth - 1, root_turn, move_prob, eps, nodes, &sf);
            flags |= sf;
            unplay_move(g, moves[i], &anchor, pc);
            if(get_fallback()){
                *out_flags = SEARCH_FLAG_ABORTED;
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
        best_score = expected_score_from_sorted(sorted, n, liq, col);
    }
    float res = prob * pass_score + (1.0f - prob) * best_score;
    *out_flags = flags;
    tt_store(tt_e, tt_key, depth, flags, res, tt_pp);
    return res;
}

int g_last_search_exact = 0;
static int g_refine_eps = 0;
static int g_last_depth = 0;

Move best_move(Game *g, Move moves[], float scores[], int n, int depth, int *nodes){
    float dummy_scores[n];
    int dummy_nodes;
    if(scores == NULL)
        scores = dummy_scores;
    if(nodes == NULL)
        nodes = &dummy_nodes;
    tt_next_search();
    if(depth == 1 || depth != g_last_depth + 1)
        g_refine_eps = 0;
    g_last_depth = depth;
    Move best_move;
    int pc = g->pass_counter;
    int root_turn = g->turn;
    Hands anchor = g->hands;
    float best_score, score;
    int all_flags = 0;
    // Refine pruned picks into an exact skip=0 solve once the tree bottoms out without hitting the horizon.
    float eps = (depth < 0 || g_refine_eps) ? 0.0f : PROB_EPS;
    if(root_turn){
        best_score = -FLT_MAX;
        for(int i = 0; i < n; i++){
            play_move(g, moves[i]);
            int sf = 0;
            score = expectiminimax(g, depth - 1, root_turn, 1.0f, eps, nodes, &sf);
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
            score = expectiminimax(g, depth - 1, root_turn, 1.0f, eps, nodes, &sf);
            all_flags |= sf;
            scores[i] = score;
            unplay_move(g, moves[i], &anchor, pc);
            if(score < best_score){
                best_score = score;
                best_move = moves[i];
            }
        }
    }
    if(!get_fallback() && !(all_flags & SEARCH_FLAG_HIT_HORIZON) && (all_flags & SEARCH_FLAG_PRUNED)){
        g_refine_eps = 1;
    }
    g_last_search_exact = (!get_fallback() && all_flags == 0);
    return best_move;
}

#ifdef _WIN32
Move iterative_deepening(Game *g, Move moves[], int n){
    SetConsoleCtrlHandler((PHANDLER_ROUTINE)interrupt_search, TRUE);
    int depth = 1, nodes = 0, prev_nodes = 0;
    float scores[n], last_scores[n];
    Move best = best_move(g, moves, scores, n, depth, &nodes), last_best;
    while(!get_fallback() && prev_nodes < nodes && !g_last_search_exact){
        last_best = best;
        prev_nodes = nodes;
        for(int i = 0; i < n; i++)
            last_scores[i] = scores[i];
        for(int i = 0; i < n; i++)
            printf("score of move [%d|%d] %d: %f\n", moves[i].play.left, moves[i].play.right, moves[i].type, last_scores[i]);
        printf("depth: %d, best move = [%d|%d] %d, nodes: %d\n", depth, last_best.play.left, last_best.play.right, last_best.type, prev_nodes);
        depth++;
        nodes = 0;
        best = best_move(g, moves, scores, n, depth, &nodes);
    }
    reset_fallback();
    for(int i = 0; i < n; i++)
        printf("score of move [%d|%d] %d: %f\n", moves[i].play.left, moves[i].play.right, moves[i].type, last_scores[i]);
    printf("best move: [%d|%d] %d\n", last_best.play.left, last_best.play.right, best.type);
    return last_best;
}
#endif