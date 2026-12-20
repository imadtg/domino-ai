#include "best_first.h"
#include "minimax.h"
#include <stdint.h>
#include <string.h>

#define SEARCH_FLAG_HIT_HORIZON (1 << 0)
#define SEARCH_FLAG_PRUNED (1 << 1)

// 16,384 nodes * 48 B = 768 kB + 128 kB heap = ~896 kB total (L2/L3-friendly, WASM-safe).
#define BF_MAX_NODES 16384
// Tiny depth tiebreaker on solid moves so equal-weight siblings expand breadth-first.
#define BF_SOLID_DECAY 0.999f

enum BFKind {
    BF_PLAY = 0,
    BF_PICK = 1
};

enum BFState {
    BF_OPEN = 0,
    BF_EXPANDED = 1,
    BF_EXACT = 2,
    BF_DEEPEN = 3
};

typedef struct {
    uint64_t k0, k1;
} BFStateKey;

typedef struct {
    BFStateKey key;       // 16 B: lossless packed state
    float score;          //  4 B: current value estimate / backed-up score
    float weight;         //  4 B: priority W(v) = cumulative root-score sensitivity
    float pass_prob;      //  4 B: cached pass_probability (BF_PLAY) or unplayable_prob (BF_PICK)
    int32_t parent;       //  4 B: parent index (-1 for root)
    int32_t first_child;  //  4 B: start index of contiguous children in arena
    uint8_t num_play;     //  1 B: play children (BF_PLAY) or playable pick children (BF_PICK)
    uint8_t has_aux;      //  1 B: 1 if aux child exists at first_child + num_play
    uint8_t kind;         //  1 B: BF_PLAY or BF_PICK
    uint8_t state;        //  1 B: BF_OPEN, BF_EXPANDED, BF_EXACT, BF_DEEPEN
    uint8_t flags;        //  1 B: bit0=max, bit1=solid, bit2=certain, bit3=sym, bit4=pick_solid_or_root, bit5=refine_exact
    uint8_t liq_sz;       //  1 B: cached liquid_groups[turn].size
    uint8_t col_sz;       //  1 B: cached collapsing_size
    uint8_t sub_depth;    //  1 B: Phase-2 stateless sub-search depth completed
} BFNode;

typedef struct {
    float weight;
    int32_t node_idx;
} HeapItem;

typedef struct {
    BFNode nodes[BF_MAX_NODES];
    HeapItem heap[BF_MAX_NODES];
    int32_t arena_used;
    int32_t heap_size;
    int32_t open_picks;
    int32_t open_plays;
    int32_t root_turn;
    int32_t root_n;
    Move root_moves[MAX_NUM_PLY_MOVE];
    int total_eval_nodes;
    int arena_full;
} BFTree;

static BFTree g_bf;

// Zero-malloc scratch Game for state unpacking
static Game g_scratch_game;
static Block g_scratch_blocks[PIPS][PIPS];
static Block g_dummy_tail, g_dummy_head;
static int g_scratch_inited = 0;

static void ensure_scratch_game(void) {
    if (!g_scratch_inited) {
        memset(&g_scratch_game, 0, sizeof(g_scratch_game));
        for (int i = 0; i < PIPS; i++) {
            for (int j = 0; j < PIPS; j++) {
                g_scratch_blocks[i][j].domino.left = i;
                g_scratch_blocks[i][j].domino.right = j;
                g_scratch_blocks[i][j].left_block = NULL;
                g_scratch_blocks[i][j].right_block = NULL;
                g_scratch_game.block_set[i][j] = &g_scratch_blocks[i][j];
            }
        }
        g_scratch_inited = 1;
    }
}

extern int get_fallback(void);
extern float expectiminimax(Game *g, int depth, int root_turn, float path_prob, float eps, int *nodes, int *out_flags);

static inline BFStateKey bf_pack_state(const Game *g) {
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
    uint64_t meta = (uint64_t)(g->hands.hand_sizes[0] & 31)
        | ((uint64_t)(g->hands.hand_sizes[1] & 31) << 5)
        | ((uint64_t)(g->hands.hand_sizes[2] & 31) << 10)
        | ((uint64_t)(l & 7) << 15)
        | ((uint64_t)(r & 7) << 18)
        | ((uint64_t)(empty & 1) << 21)
        | ((uint64_t)(g->turn & 1) << 22)
        | ((uint64_t)(g->pass_counter & 3) << 23);
    k1 |= (meta << 21);
    return (BFStateKey){ k0, k1 };
}

static void bf_unpack_state(BFStateKey key, Game *g) {
    memset(&g->hands, 0, sizeof(g->hands));
    uint64_t k0 = key.k0;
    uint64_t k1 = key.k1;
    int shift = 0;
    for (int i = 0; i < 6; i++) {
        for (int j = 0; j <= i; j++) {
            int mask = (int)((k0 >> shift) & 7u);
            shift += 3;
            g->hands.ownership[i][j] = mask;
            g->hands.ownership[j][i] = mask;
            if (mask) {
                int w = i + j;
                if (!(mask & (mask - 1))) {
                    int p = __builtin_ctz(mask);
                    g->hands.solid_groups[p].size++;
                    g->hands.solid_groups[p].weight += w;
                } else {
                    if (mask & 1) { g->hands.liquid_groups[0].size++; g->hands.liquid_groups[0].weight += w; }
                    if (mask & 2) { g->hands.liquid_groups[1].size++; g->hands.liquid_groups[1].weight += w; }
                    if (mask & 4) { g->hands.liquid_groups[2].size++; g->hands.liquid_groups[2].weight += w; }
                }
            }
        }
    }
    shift = 0;
    for (int j = 0; j <= 6; j++) {
        int mask = (int)((k1 >> shift) & 7u);
        shift += 3;
        g->hands.ownership[6][j] = mask;
        g->hands.ownership[j][6] = mask;
        if (mask) {
            int w = 6 + j;
            if (!(mask & (mask - 1))) {
                int p = __builtin_ctz(mask);
                g->hands.solid_groups[p].size++;
                g->hands.solid_groups[p].weight += w;
            } else {
                if (mask & 1) { g->hands.liquid_groups[0].size++; g->hands.liquid_groups[0].weight += w; }
                if (mask & 2) { g->hands.liquid_groups[1].size++; g->hands.liquid_groups[1].weight += w; }
                if (mask & 4) { g->hands.liquid_groups[2].size++; g->hands.liquid_groups[2].weight += w; }
            }
        }
    }
    uint64_t meta = k1 >> 21;
    g->hands.hand_sizes[0] = (int)(meta & 31u);
    g->hands.hand_sizes[1] = (int)((meta >> 5) & 31u);
    g->hands.hand_sizes[2] = (int)((meta >> 10) & 31u);
    int l = (int)((meta >> 15) & 7u);
    int r = (int)((meta >> 18) & 7u);
    int empty = (int)((meta >> 21) & 1u);
    g->turn = (int)((meta >> 22) & 1u);
    g->pass_counter = (int)((meta >> 23) & 3u);
    if (empty) {
        g->snake.head = NULL;
        g->snake.tail = NULL;
    } else {
        g_dummy_tail.domino.left = l;
        g_dummy_tail.domino.right = r;
        g_dummy_tail.left_block = NULL;
        g_dummy_tail.right_block = &g_dummy_head;
        g_dummy_head.domino.left = l;
        g_dummy_head.domino.right = r;
        g_dummy_head.left_block = &g_dummy_tail;
        g_dummy_head.right_block = NULL;
        g->snake.tail = &g_dummy_tail;
        g->snake.head = &g_dummy_head;
    }
}

static inline void heap_push(BFTree *t, int32_t node_idx, float weight) {
    int i = t->heap_size++;
    while (i > 0) {
        int p = (i - 1) >> 1;
        if (t->heap[p].weight >= weight) break;
        t->heap[i] = t->heap[p];
        i = p;
    }
    t->heap[i].weight = weight;
    t->heap[i].node_idx = node_idx;
    if (t->nodes[node_idx].kind == BF_PICK) t->open_picks++;
    else t->open_plays++;
}

static inline int32_t heap_pop(BFTree *t) {
    int32_t res = t->heap[0].node_idx;
    HeapItem last = t->heap[--t->heap_size];
    int i = 0;
    int half = t->heap_size >> 1;
    while (i < half) {
        int l = (i << 1) + 1;
        int r = l + 1;
        int best = (r < t->heap_size && t->heap[r].weight > t->heap[l].weight) ? r : l;
        if (last.weight >= t->heap[best].weight) break;
        t->heap[i] = t->heap[best];
        i = best;
    }
    if (t->heap_size > 0) t->heap[i] = last;
    if (t->nodes[res].kind == BF_PICK) t->open_picks--;
    else t->open_plays--;
    return res;
}

typedef struct { float score; int is_certain; int is_symmetric; } BFScoredMove;

static float bf_expected_from_sorted(const BFScoredMove sorted[], int n, int liquid_size, int collapsing_size) {
    float scores[MAX_NUM_PLY_MOVE];
    int seen_sym = 0, uniq = 0;
    for (int i = 0; i < n; i++) {
        if (sorted[i].is_symmetric) {
            if (seen_sym) continue;
            seen_sym = 1;
        }
        scores[uniq] = sorted[i].score;
        if (sorted[i].is_certain || (liquid_size - uniq) == collapsing_size) {
            uniq++;
            break;
        }
        uniq++;
    }
    float acc = scores[uniq - 1];
    for (int i = uniq - 2; i >= 0; i--) {
        float prob_owned = (float)collapsing_size / (liquid_size - i);
        acc = prob_owned * scores[i] + (1.0f - prob_owned) * acc;
    }
    return acc;
}

static void bf_recompute_node(BFTree *t, int32_t idx) {
    BFNode *nd = &t->nodes[idx];
    int32_t fc = nd->first_child;
    int all_exact = 1;
    float new_score = 0.0f;

    if (nd->kind == BF_PLAY) {
        int n = nd->num_play;
        float pass_score = 0.0f;
        if (nd->has_aux) {
            const BFNode *aux = &t->nodes[fc + n];
            pass_score = aux->score;
            if (aux->state != BF_EXACT) all_exact = 0;
        }
        if (n == 0) {
            new_score = pass_score;
        } else {
            int maximizing = (nd->flags & 1) != 0;
            int is_solid = (nd->flags & 2) != 0;
            float best_score;
            if (is_solid) {
                best_score = maximizing ? -FLT_MAX : FLT_MAX;
                for (int i = 0; i < n; i++) {
                    const BFNode *ch = &t->nodes[fc + i];
                    if (ch->state != BF_EXACT) all_exact = 0;
                    if (maximizing ? (ch->score > best_score) : (ch->score < best_score))
                        best_score = ch->score;
                }
            } else {
                BFScoredMove sorted[MAX_NUM_PLY_MOVE];
                for (int i = 0; i < n; i++) {
                    const BFNode *ch = &t->nodes[fc + i];
                    if (ch->state != BF_EXACT) all_exact = 0;
                    BFScoredMove entry = {
                        .score = ch->score,
                        .is_certain = (ch->flags & 4) != 0,
                        .is_symmetric = (ch->flags & 8) != 0,
                    };
                    int j = i;
                    while (j > 0 && (maximizing ? (entry.score > sorted[j - 1].score) : (entry.score < sorted[j - 1].score))) {
                        sorted[j] = sorted[j - 1];
                        j--;
                    }
                    sorted[j] = entry;
                }
                best_score = bf_expected_from_sorted(sorted, n, nd->liq_sz, nd->col_sz);
            }
            new_score = nd->pass_prob * pass_score + (1.0f - nd->pass_prob) * best_score;
        }
    } else {
        int n = nd->num_play;
        float sum = 0.0f;
        for (int i = 0; i < n; i++) {
            const BFNode *ch = &t->nodes[fc + i];
            if (ch->state != BF_EXACT) all_exact = 0;
            sum += ch->score;
        }
        float play_avg = (n > 0) ? (sum / n) : 0.0f;
        if (nd->flags & 16) {
            new_score = play_avg;
        } else {
            float unplay_score = 0.0f;
            if (nd->has_aux) {
                const BFNode *aux = &t->nodes[fc + n];
                if (aux->state != BF_EXACT) all_exact = 0;
                unplay_score = aux->score;
            }
            new_score = nd->pass_prob * unplay_score + (1.0f - nd->pass_prob) * play_avg;
        }
    }

    nd->score = new_score;
    if (all_exact) nd->state = BF_EXACT;
}

static void bf_backprop(BFTree *t, int32_t start_idx) {
    int32_t cur = start_idx;
    while (cur >= 0) {
        float old_score = t->nodes[cur].score;
        uint8_t old_state = t->nodes[cur].state;
        bf_recompute_node(t, cur);
        if (t->nodes[cur].score == old_score && t->nodes[cur].state == old_state)
            break;
        cur = t->nodes[cur].parent;
    }
}

static void bf_expand_play_in_place(BFTree *t, int32_t idx, Game *g, int expand_children_if_opp);

static void bf_init_play_leaf(BFTree *t, int32_t idx, int32_t parent, Game *g, float weight, uint8_t child_flags, int expand_if_opp) {
    BFNode *nd = &t->nodes[idx];
    nd->parent = parent;
    nd->first_child = -1;
    nd->num_play = 0;
    nd->has_aux = 0;
    nd->kind = BF_PLAY;
    nd->flags = child_flags;
    nd->pass_prob = 0.0f;
    nd->liq_sz = 0;
    nd->col_sz = 0;
    nd->sub_depth = 0;
    nd->weight = weight;
    t->total_eval_nodes++;
    if (over(g)) {
        nd->score = endgame_evaluation(g);
        nd->state = BF_EXACT;
        nd->key.k0 = 0;
        nd->key.k1 = 0;
        return;
    }
    if (expand_if_opp && g->turn != t->root_turn && !t->arena_full && t->arena_used + MAX_NUM_PLY_MOVE + 1 < BF_MAX_NODES) {
        bf_expand_play_in_place(t, idx, g, 0);
        return;
    }
    nd->score = heuristic_evaluation(g);
    nd->state = BF_OPEN;
    nd->key = bf_pack_state(g);
    heap_push(t, idx, weight);
}

static void bf_expand_play_in_place(BFTree *t, int32_t idx, Game *g, int expand_children_if_opp) {
    Move moves[MAX_NUM_PLY_MOVE];
    int n = 0, cant_pass = 0;
    get_playing_moves(g, moves, &n, &cant_pass);
    float pass_prob = cant_pass ? 0.0f : pass_probability_from_num_moves(g, n);
    int has_aux = (pass_prob != 0.0f);
    int total_children = n + has_aux;

    if (t->arena_used + total_children > BF_MAX_NODES) {
        t->arena_full = 1;
        BFNode *nd = &t->nodes[idx];
        nd->score = heuristic_evaluation(g);
        nd->key = bf_pack_state(g);
        nd->state = BF_DEEPEN;
        heap_push(t, idx, nd->weight);
        return;
    }

    int32_t fc = t->arena_used;
    t->arena_used += total_children;

    BFNode *nd = &t->nodes[idx];
    nd->first_child = fc;
    nd->num_play = (uint8_t)n;
    nd->has_aux = (uint8_t)has_aux;
    nd->pass_prob = pass_prob;
    nd->state = BF_EXPANDED;
    int maximizing = (g->turn != 0);
    int is_solid = hand_is_solid(g->turn, &g->hands);
    nd->flags = (uint8_t)((nd->flags & 12) | (maximizing ? 1 : 0) | (is_solid ? 2 : 0));

    float W = nd->weight;
    int pc = g->pass_counter;
    Hands anchor = g->hands;

    if (n > 0) {
        float play_prob = W * (1.0f - pass_prob);
        float child_w;
        if (is_solid) {
            child_w = play_prob * BF_SOLID_DECAY;
        } else {
            int liq = g->hands.liquid_groups[g->turn].size;
            int col = g->hands.hand_sizes[g->turn] - g->hands.solid_groups[g->turn].size;
            nd->liq_sz = (uint8_t)liq;
            nd->col_sz = (uint8_t)col;
            child_w = play_prob * ((float)col / liq);
        }
        for (int i = 0; i < n; i++) {
            uint8_t cf = 0;
            if (!is_solid) {
                if (certain(&g->hands, moves[i].play.left, moves[i].play.right)) cf |= 4;
                if (symmetric_non_double_move(&g->snake, moves[i])) cf |= 8;
            }
            play_move(g, moves[i]);
            bf_init_play_leaf(t, fc + i, idx, g, child_w, cf, expand_children_if_opp);
            unplay_move(g, moves[i], &anchor, pc);
        }
    }

    if (has_aux) {
        float branch_w = W * pass_prob;
        int32_t aux_idx = fc + n;
        if (boneyard_is_pickable(&g->hands)) {
            if (is_passing(g, BONEYARD)) {
                Move pick_all;
                pick_all.type = IMPERFECT_PICK;
                pick_all.imperfect_pick.count = g->hands.hand_sizes[BONEYARD];
                imperfect_pick(g, pick_all);
                bf_init_play_leaf(t, aux_idx, idx, g, branch_w, 0, expand_children_if_opp);
                undo_imperfect_pick(g, &anchor);
            } else {
                absence_event(g);
                Move pms[DCOUNT];
                int nperf = 0;
                if (hand_is_solid(BONEYARD, &g->hands) && g->hands.hand_sizes[BONEYARD] == 1)
                    get_perfect_picking_moves(g, pms, &nperf);
                if (nperf == 1) {
                    perfect_pick(g, pms[0]);
                    bf_init_play_leaf(t, aux_idx, idx, g, branch_w, 0, expand_children_if_opp);
                    undo_perfect_pick(g, &anchor);
                } else {
                    BFNode *pk = &t->nodes[aux_idx];
                    pk->parent = idx;
                    pk->first_child = -1;
                    pk->num_play = 0;
                    pk->has_aux = 0;
                    pk->kind = BF_PICK;
                    pk->state = BF_OPEN;
                    pk->flags = (hand_is_solid(BONEYARD, &g->hands) || g->turn == t->root_turn) ? 16 : 0;
                    pk->pass_prob = 0.0f;
                    pk->liq_sz = 0;
                    pk->col_sz = 0;
                    pk->sub_depth = 0;
                    pk->weight = branch_w;
                    pk->score = pick_loss_evaluation(g);
                    pk->key = bf_pack_state(g);
                    t->total_eval_nodes++;
                    heap_push(t, aux_idx, branch_w);
                }
                undo_absence_event(g, &anchor);
            }
        } else {
            pass(g);
            bf_init_play_leaf(t, aux_idx, idx, g, branch_w, 0, expand_children_if_opp);
            undo_pass(g, &anchor);
        }
    }

    bf_recompute_node(t, idx);
}

static void bf_expand_pick(BFTree *t, int32_t idx, Game *g) {
    BFNode *nd = &t->nodes[idx];
    Hands post_absence = g->hands;
    float W = nd->weight;

    if (nd->flags & 16) {
        Move pms[DCOUNT];
        int nperf = 0;
        get_perfect_picking_moves(g, pms, &nperf);
        if (t->arena_used + nperf > BF_MAX_NODES) {
            t->arena_full = 1;
            nd->state = BF_DEEPEN;
            heap_push(t, idx, W);
            return;
        }
        int32_t fc = t->arena_used;
        t->arena_used += nperf;
        nd->first_child = fc;
        nd->num_play = (uint8_t)nperf;
        nd->has_aux = 0;
        nd->state = BF_EXPANDED;
        float child_w = (nperf > 0) ? (W / nperf) : 0.0f;
        for (int i = 0; i < nperf; i++) {
            perfect_pick(g, pms[i]);
            bf_init_play_leaf(t, fc + i, idx, g, child_w, 0, 1);
            undo_perfect_pick(g, &post_absence);
        }
    } else {
        Move ppms[MAX_NUM_PLY_MOVE];
        int nplayperf = 0;
        get_playable_perfect_picking_moves(g, ppms, &nplayperf);
        float unplay_prob = pick_unplayable_domino_probability_from_moves(g, ppms, nplayperf);
        int has_unplay = (unplay_prob != 0.0f);
        int total_children = nplayperf + has_unplay;
        if (t->arena_used + total_children > BF_MAX_NODES) {
            t->arena_full = 1;
            nd->state = BF_DEEPEN;
            heap_push(t, idx, W);
            return;
        }
        int32_t fc = t->arena_used;
        t->arena_used += total_children;
        nd->first_child = fc;
        nd->num_play = (uint8_t)nplayperf;
        nd->has_aux = (uint8_t)has_unplay;
        nd->pass_prob = unplay_prob;
        nd->state = BF_EXPANDED;
        if (nplayperf > 0) {
            float child_w = W * (1.0f - unplay_prob) / nplayperf;
            for (int i = 0; i < nplayperf; i++) {
                perfect_pick(g, ppms[i]);
                bf_init_play_leaf(t, fc + i, idx, g, child_w, 0, 1);
                undo_perfect_pick(g, &post_absence);
            }
        }
        if (has_unplay) {
            Move pick_unplay = { .type = IMPERFECT_PICK, .imperfect_pick = { 1 } };
            imperfect_pick(g, pick_unplay);
            bf_init_play_leaf(t, fc + nplayperf, idx, g, W * unplay_prob, 0, 1);
            undo_imperfect_pick(g, &post_absence);
        }
    }

    bf_backprop(t, idx);
}

static void bf_deepen_leaf(BFTree *t, int32_t idx, Game *g) {
    BFNode *nd = &t->nodes[idx];
    int d;
    if (nd->kind == BF_PLAY && g->turn != t->root_turn) {
        d = (nd->sub_depth == 0) ? 1 : (nd->sub_depth + 2);
    } else {
        d = nd->sub_depth + 2;
    }
    float heap_top = (t->heap_size > 0) ? t->heap[0].weight : 0.0f;
    float next_w = nd->weight * 0.25f;
    float water_eps = (heap_top < next_w) ? heap_top : next_w;
    if (nd->flags & 32) water_eps = 0.0f;

    int nodes = 0, flags = 0;
    float score;
    if (nd->kind == BF_PLAY) {
        score = expectiminimax(g, d, t->root_turn, nd->weight, water_eps, &nodes, &flags);
    } else {
        Hands post_absence = g->hands;
        if (nd->flags & 16) {
            Move pms[DCOUNT];
            int nperf = 0;
            get_perfect_picking_moves(g, pms, &nperf);
            score = 0.0f;
            if (nperf > 0) {
                float cp = nd->weight / nperf;
                for (int i = 0; i < nperf; i++) {
                    perfect_pick(g, pms[i]);
                    int sf = 0;
                    score += expectiminimax(g, d - 1, t->root_turn, cp, water_eps, &nodes, &sf);
                    flags |= sf;
                    undo_perfect_pick(g, &post_absence);
                    if (get_fallback()) break;
                }
                score /= nperf;
            }
        } else {
            Move ppms[MAX_NUM_PLY_MOVE];
            int nplayperf = 0;
            get_playable_perfect_picking_moves(g, ppms, &nplayperf);
            float unplay_prob = pick_unplayable_domino_probability_from_moves(g, ppms, nplayperf);
            float ps = 0.0f, us = 0.0f;
            if (nplayperf > 0) {
                float cp = nd->weight * (1.0f - unplay_prob) / nplayperf;
                for (int i = 0; i < nplayperf; i++) {
                    perfect_pick(g, ppms[i]);
                    int sf = 0;
                    ps += expectiminimax(g, d - 1, t->root_turn, cp, water_eps, &nodes, &sf);
                    flags |= sf;
                    undo_perfect_pick(g, &post_absence);
                    if (get_fallback()) break;
                }
                ps /= nplayperf;
            }
            if (!get_fallback() && unplay_prob != 0.0f) {
                Move pu = { .type = IMPERFECT_PICK, .imperfect_pick = { 1 } };
                imperfect_pick(g, pu);
                int sf = 0;
                us = expectiminimax(g, d - 1, t->root_turn, nd->weight * unplay_prob, water_eps, &nodes, &sf);
                flags |= sf;
                undo_imperfect_pick(g, &post_absence);
            }
            score = unplay_prob * us + (1.0f - unplay_prob) * ps;
        }
    }
    t->total_eval_nodes += nodes;
    if (get_fallback()) return;

    nd->score = score;
    nd->sub_depth = (uint8_t)d;
    if (flags == 0) {
        nd->state = BF_EXACT;
    } else {
        if ((flags & SEARCH_FLAG_PRUNED) && !(flags & SEARCH_FLAG_HIT_HORIZON))
            nd->flags |= 32;
        nd->weight = next_w;
        heap_push(t, idx, nd->weight);
    }
    bf_backprop(t, nd->parent);
}

void bf_init(Game *g, const Move moves[], int n) {
    ensure_scratch_game();
    BFTree *t = &g_bf;
    t->arena_used = 1 + n;
    t->heap_size = 0;
    t->open_picks = 0;
    t->open_plays = 0;
    t->root_turn = g->turn;
    t->root_n = n;
    t->total_eval_nodes = 0;
    t->arena_full = 0;

    BFNode *root = &t->nodes[0];
    memset(root, 0, sizeof(*root));
    root->parent = -1;
    root->first_child = 1;
    root->num_play = (uint8_t)n;
    root->kind = BF_PLAY;
    root->state = BF_EXPANDED;
    root->flags = (uint8_t)((g->turn != 0 ? 1 : 0) | 2);
    root->weight = 1.0f;

    int pc = g->pass_counter;
    Hands anchor = g->hands;
    for (int i = 0; i < n; i++) {
        t->root_moves[i] = moves[i];
        play_move(g, moves[i]);
        bf_init_play_leaf(t, 1 + i, 0, g, 1.0f, 0, 1);
        unplay_move(g, moves[i], &anchor, pc);
    }
    bf_recompute_node(t, 0);
}

int bf_step(int max_expansions) {
    BFTree *t = &g_bf;
    int exp = 0;
    while (t->heap_size > 0 && exp < max_expansions) {
        if (get_fallback()) return 0;
        int32_t idx = heap_pop(t);
        BFNode *nd = &t->nodes[idx];
        if (nd->state == BF_EXACT) continue;
        bf_unpack_state(nd->key, &g_scratch_game);
        if (t->arena_full || nd->state == BF_DEEPEN) {
            bf_deepen_leaf(t, idx, &g_scratch_game);
        } else if (nd->kind == BF_PLAY) {
            bf_expand_play_in_place(t, idx, &g_scratch_game, 1);
            bf_backprop(t, nd->parent);
        } else {
            bf_expand_pick(t, idx, &g_scratch_game);
        }
        exp++;
    }
    return (t->heap_size == 0 && !get_fallback());
}

Move bf_best_move(float *out_score, int *out_nodes, int *out_pruned, int *out_hit_horizon) {
    BFTree *t = &g_bf;
    int maximizing = (t->root_turn != 0);
    float best_score = maximizing ? -FLT_MAX : FLT_MAX;
    int best_i = 0;
    for (int i = 0; i < t->root_n; i++) {
        float s = t->nodes[1 + i].score;
        if (maximizing ? (s > best_score) : (s < best_score)) {
            best_score = s;
            best_i = i;
        }
    }
    if (out_score) *out_score = best_score;
    if (out_nodes) *out_nodes = t->total_eval_nodes;
    if (out_pruned) *out_pruned = (t->open_picks > 0);
    if (out_hit_horizon) *out_hit_horizon = (t->open_plays > 0);
    return t->root_moves[best_i];
}
