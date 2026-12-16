#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <pthread.h>
#include <time.h>
#endif

#include "../src/game.h"
#include "../src/minimax.h"

extern int get_fallback(void);
extern void set_fallback(void);
extern void reset_fallback(void);

#define PLAYED -1
#define MAX_PIP_SCORE 168.001f

typedef struct {
    uint64_t state;
} Rng;

static uint64_t rng_next(Rng *rng) {
    uint64_t x = rng->state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rng->state = x;
    return x * 2685821657736338717ULL;
}

static int rng_int(Rng *rng, int bound) {
    return (int)(rng_next(rng) % (uint64_t)bound);
}

typedef struct {
    int owner[PIPS][PIPS]; // 0, 1, BONEYARD, or PLAYED
    int count[NP + 1];
    int played;
    int snake_empty;
    int snake_left;
    int snake_right;
    int turn;
    int pass_counter;
} Truth;

static Game *alloc_and_init_game(void) {
    Game *g = calloc(1, sizeof(Game));
    if (!g) {
        fprintf(stderr, "OOM allocating Game\n");
        exit(2);
    }
    init_game(g);
    return g;
}

static void destroy_game(Game *g) {
    if (!g) return;
    for (int i = 0; i < PIPS; i++) {
        for (int j = 0; j < PIPS; j++) {
            free(g->block_set[i][j]);
        }
    }
    free(g);
}

static int truth_is_over(const Truth *t) {
    if (t->pass_counter == NP) return 1;
    for (int p = 0; p < NP; p++) {
        if (t->count[p] == 0) return 1;
    }
    return 0;
}

static int truth_piece_playable(const Truth *t, int l, int r) {
    if (t->snake_empty) return 1;
    return l == t->snake_left || r == t->snake_left ||
           l == t->snake_right || r == t->snake_right;
}

static void fail(uint64_t seed, int game_idx, int ply, const char *msg) {
    fprintf(stderr, "FUZZ FAILURE (seed=%llu game=%d ply=%d): %s\n",
            (unsigned long long)seed, game_idx, ply, msg);
    exit(1);
}

#ifndef _WIN32
static void *delayed_cancel_thread(void *arg) {
    long delay_ns = *(long *)arg;
    struct timespec ts = { .tv_sec = 0, .tv_nsec = delay_ns };
    nanosleep(&ts, NULL);
    set_fallback();
    return NULL;
}
#endif

static void verify_game(Game *g, const Truth *t, int perspective,
                        uint64_t seed, int game_idx, int ply) {
    if (g->turn != t->turn) {
        fail(seed, game_idx, ply, "turn mismatch");
    }
    if (g->pass_counter != t->pass_counter) {
        fail(seed, game_idx, ply, "pass_counter mismatch");
    }
    if (over(g) != truth_is_over(t)) {
        fail(seed, game_idx, ply, "over() mismatch");
    }

    if (t->snake_empty) {
        if (g->snake.head != NULL || g->snake.tail != NULL) {
            fail(seed, game_idx, ply, "expected empty snake");
        }
    } else {
        if (g->snake.head == NULL || g->snake.tail == NULL) {
            fail(seed, game_idx, ply, "expected non-empty snake");
        }
        if (g->snake.tail->domino.left != t->snake_left ||
            g->snake.head->domino.right != t->snake_right) {
            fail(seed, game_idx, ply, "snake ends mismatch");
        }
    }

    int total_hands = 0;
    for (int p = 0; p <= BONEYARD; p++) {
        if (g->hands.hand_sizes[p] != t->count[p]) {
            fail(seed, game_idx, ply, "hand_sizes mismatch with truth");
        }
        total_hands += g->hands.hand_sizes[p];
    }
    if (total_hands + t->played != DCOUNT) {
        fail(seed, game_idx, ply, "tile conservation violated");
    }

    for (int i = 0; i < PIPS; i++) {
        for (int j = 0; j < PIPS; j++) {
            if (g->hands.ownership[i][j] != g->hands.ownership[j][i]) {
                fail(seed, game_idx, ply, "ownership matrix asymmetry");
            }
        }
    }

    int solid_counts[NP + 1] = {0};
    for (int i = 0; i < PIPS; i++) {
        for (int j = 0; j <= i; j++) {
            int mask = g->hands.ownership[i][j];
            int true_owner = t->owner[i][j];
            if (true_owner == PLAYED) {
                if (mask != 0) {
                    fail(seed, game_idx, ply, "played tile still has owner bit");
                }
            } else {
                if (!(mask & (1 << true_owner))) {
                    fail(seed, game_idx, ply, "true owner ruled out in belief");
                }
                if (true_owner == perspective && mask != (1 << perspective)) {
                    fail(seed, game_idx, ply, "perspective player lost certainty of own tile");
                }
                for (int p = 0; p <= BONEYARD; p++) {
                    if (sole_possession(p, &g->hands, i, j)) {
                        solid_counts[p]++;
                        if (p != true_owner) {
                            fail(seed, game_idx, ply, "false certainty in belief");
                        }
                    }
                }
            }
        }
    }

    for (int p = 0; p <= BONEYARD; p++) {
        int calc_sw = calc_solid_weight(p, &g->hands);
        int calc_ls = 0;
        int calc_lw = calc_liquid_weight(p, &g->hands, &calc_ls);
        if (g->hands.solid_groups[p].size != solid_counts[p]) {
            fail(seed, game_idx, ply, "solid_groups.size drift");
        }
        if (g->hands.solid_groups[p].weight != calc_sw) {
            fail(seed, game_idx, ply, "solid_groups.weight drift");
        }
        if (g->hands.liquid_groups[p].size != calc_ls) {
            fail(seed, game_idx, ply, "liquid_groups.size drift");
        }
        if (g->hands.liquid_groups[p].weight != calc_lw) {
            fail(seed, game_idx, ply, "liquid_groups.weight drift");
        }
        if (g->hands.solid_groups[p].size > g->hands.hand_sizes[p]) {
            fail(seed, game_idx, ply, "solid size exceeds hand_size");
        }
        if (g->hands.solid_groups[p].size + g->hands.liquid_groups[p].size < g->hands.hand_sizes[p]) {
            fail(seed, game_idx, ply, "solid + liquid < hand_size");
        }
    }
}

static void assert_same_game(const Game *a, const Hands *saved_hands,
                             int saved_turn, int saved_pc,
                             const Block *saved_head, const Block *saved_tail,
                             uint64_t seed, int game_idx, int ply, const char *ctx) {
    if (a->turn != saved_turn || a->pass_counter != saved_pc ||
        a->snake.head != saved_head || a->snake.tail != saved_tail ||
        memcmp(&a->hands, saved_hands, sizeof(Hands)) != 0) {
        fail(seed, game_idx, ply, ctx);
    }
}

static void init_belief_from_truth(Game *g, const Truth *t, int perspective) {
    for (int p = 0; p <= BONEYARD; p++) {
        g->hands.hand_sizes[p] = t->count[p];
    }
    for (int i = 0; i < PIPS; i++) {
        for (int j = 0; j <= i; j++) {
            if (t->owner[i][j] == perspective) {
                collapse_piece(perspective, &g->hands, i, j);
            }
        }
    }
    emit_collapse(&g->hands);
    g->turn = t->turn;
}

static void apply_truth_play(Truth *t, Move move) {
    int hi = move.play.left >= move.play.right ? move.play.left : move.play.right;
    int lo = move.play.left >= move.play.right ? move.play.right : move.play.left;
    t->owner[hi][lo] = PLAYED;
    t->owner[lo][hi] = PLAYED;
    t->count[t->turn]--;
    t->played++;
    if (t->snake_empty) {
        t->snake_empty = 0;
        t->snake_left = move.play.left;
        t->snake_right = move.play.right;
    } else if (move.type == LEFT) {
        t->snake_left = move.play.left;
    } else {
        t->snake_right = move.play.right;
    }
    t->turn = (t->turn + 1) % NP;
    t->pass_counter = 0;
}

static void run_game(Rng *rng, uint64_t seed, int game_idx) {
    Domino deck[DCOUNT];
    int idx = 0;
    for (int i = 0; i < PIPS; i++) {
        for (int j = 0; j <= i; j++) {
            deck[idx].left = i;
            deck[idx].right = j;
            idx++;
        }
    }
    for (int i = DCOUNT - 1; i > 0; i--) {
        int j = rng_int(rng, i + 1);
        Domino tmp = deck[i];
        deck[i] = deck[j];
        deck[j] = tmp;
    }

    int h0, h1;
    int shape = rng_int(rng, 4);
    if (shape < 2) {
        // Standard 7/7 + 14 boneyard
        h0 = 7;
        h1 = 7;
    } else if (shape == 2) {
        // Random mid-sized hands with boneyard
        h0 = 2 + rng_int(rng, 6);
        h1 = 2 + rng_int(rng, 6);
    } else {
        // Tight / zero-or-small boneyard endgame-ish deals (using all 28 tiles)
        h0 = 10 + rng_int(rng, 5); // 10..14
        h1 = 10 + rng_int(rng, 19 - h0); // h0 + h1 <= 28
    }
    int by = DCOUNT - h0 - h1;

    Truth truth;
    memset(&truth, 0, sizeof(truth));
    for (int i = 0; i < PIPS; i++) {
        for (int j = 0; j < PIPS; j++) {
            truth.owner[i][j] = PLAYED;
        }
    }
    int d = 0;
    for (int k = 0; k < h0; k++, d++) {
        truth.owner[deck[d].left][deck[d].right] = 0;
        truth.owner[deck[d].right][deck[d].left] = 0;
    }
    for (int k = 0; k < h1; k++, d++) {
        truth.owner[deck[d].left][deck[d].right] = 1;
        truth.owner[deck[d].right][deck[d].left] = 1;
    }
    Domino boneyard_stack[DCOUNT];
    int boneyard_top = 0;
    for (int k = 0; k < by; k++, d++) {
        truth.owner[deck[d].left][deck[d].right] = BONEYARD;
        truth.owner[deck[d].right][deck[d].left] = BONEYARD;
        boneyard_stack[boneyard_top++] = deck[d];
    }
    truth.count[0] = h0;
    truth.count[1] = h1;
    truth.count[BONEYARD] = by;
    truth.played = 0;
    truth.snake_empty = 1;
    truth.turn = rng_int(rng, NP);
    truth.pass_counter = 0;

    Game *belief[NP];
    for (int p = 0; p < NP; p++) {
        belief[p] = alloc_and_init_game();
        init_belief_from_truth(belief[p], &truth, p);
        verify_game(belief[p], &truth, p, seed, game_idx, 0);
    }

    int ply = 0;
    while (!truth_is_over(&truth)) {
        ply++;
        if (ply > 120) {
            fail(seed, game_idx, ply, "game exceeded 120 plies");
        }
        int active = truth.turn;
        int other = (active + 1) % NP;

        // Check if active player has any playable tile in truth
        int has_playable = 0;
        for (int i = 0; i < PIPS && !has_playable; i++) {
            for (int j = 0; j <= i; j++) {
                if (truth.owner[i][j] == active && truth_piece_playable(&truth, i, j)) {
                    has_playable = 1;
                    break;
                }
            }
        }

        if (!has_playable) {
            int unplayable_drawn = 0;
            int found_playable = 0;
            Domino playable_tile = {0, 0};

            while (truth.count[BONEYARD] > 0) {
                Domino drawn = boneyard_stack[--boneyard_top];
                truth.owner[drawn.left][drawn.right] = active;
                truth.owner[drawn.right][drawn.left] = active;
                truth.count[active]++;
                truth.count[BONEYARD]--;

                Move pmove;
                pmove.type = PERFECT_PICK;
                pmove.perfect_pick = drawn;
                perfect_pick(belief[active], pmove);
                verify_game(belief[active], &truth, active, seed, game_idx, ply);

                if (truth_piece_playable(&truth, drawn.left, drawn.right)) {
                    found_playable = 1;
                    playable_tile = drawn;
                    break;
                }
                unplayable_drawn++;
            }

            if (unplayable_drawn > 0 || (found_playable && rng_int(rng, 2) == 0)) {
                Move imove;
                imove.type = IMPERFECT_PICK;
                imove.imperfect_pick.count = unplayable_drawn;
                imperfect_pick(belief[other], imove);
            }

            if (found_playable) {
                Move pmove;
                pmove.type = PERFECT_PICK;
                pmove.perfect_pick = playable_tile;
                perfect_pick(belief[other], pmove);
                verify_game(belief[other], &truth, other, seed, game_idx, ply);
            } else {
                verify_game(belief[other], &truth, other, seed, game_idx, ply);
                truth.turn = other;
                truth.pass_counter++;
                pass(belief[0]);
                pass(belief[1]);
                verify_game(belief[0], &truth, 0, seed, game_idx, ply);
                verify_game(belief[1], &truth, 1, seed, game_idx, ply);
                continue;
            }
        }

        // Active player has at least one playable tile
        Move moves[DCOUNT];
        int n = 0;
        int cant_pass = 0;
        get_playing_moves(belief[active], moves, &n, &cant_pass);
        if (n <= 0 || cant_pass != 1) {
            fail(seed, game_idx, ply, "expected legal moves and cant_pass == 1");
        }
        for (int i = 0; i < n; i++) {
            if (!playable_move(&belief[active]->snake, moves[i].type,
                               moves[i].play.left, moves[i].play.right)) {
                fail(seed, game_idx, ply, "get_playing_moves returned illegal move");
            }
            if (truth.owner[moves[i].play.left][moves[i].play.right] != active) {
                fail(seed, game_idx, ply, "get_playing_moves returned unowned tile");
            }
        }

        // Choose search settings: test expectiminimax (skip=1 and skip=0) and minimax
        int use_minimax = (rng_int(rng, 8) == 0);
        int skip = use_minimax ? 1 : (rng_int(rng, 4) == 0 ? 0 : 1);
        int depth = 1 + rng_int(rng, 2); // depth 1 or 2 for speed, occasional depth 3 or exact
        if (truth.count[0] + truth.count[1] <= 6 && truth.count[BONEYARD] == 0) {
            depth = -1;
        } else if (rng_int(rng, 6) == 0) {
            depth = 3;
        }

        Hands saved_hands = belief[active]->hands;
        int saved_turn = belief[active]->turn;
        int saved_pc = belief[active]->pass_counter;
        Block *saved_head = belief[active]->snake.head;
        Block *saved_tail = belief[active]->snake.tail;

        // Periodically test mid-search / pre-search fallback unwind safety
        if (rng_int(rng, 5) == 0) {
            float dummy_scores[DCOUNT];
            int dummy_nodes = 0;
            set_fallback();
            best_move(belief[active], moves, dummy_scores, n, 3, 1, &dummy_nodes, expectiminimax);
            assert_same_game(belief[active], &saved_hands, saved_turn, saved_pc,
                             saved_head, saved_tail, seed, game_idx, ply,
                             "aborted best_move mutated Game state");
            reset_fallback();
        }
#ifndef _WIN32
        // Periodically interrupt a deep search mid-recursion from a second thread
        if (ply <= 4 && rng_int(rng, 40) == 0) {
            float dummy_scores[DCOUNT];
            int dummy_nodes = 0;
            long delay_ns = 100000L; // 100us
            pthread_t tid;
            if (pthread_create(&tid, NULL, delayed_cancel_thread, &delay_ns) == 0) {
                best_move(belief[active], moves, dummy_scores, n, 6, 1, &dummy_nodes, expectiminimax);
                pthread_join(tid, NULL);
                assert_same_game(belief[active], &saved_hands, saved_turn, saved_pc,
                                 saved_head, saved_tail, seed, game_idx, ply,
                                 "mid-recursion aborted best_move mutated Game state");
                reset_fallback();
            }
        }
#endif

        float scores[DCOUNT];
        int nodes = 0;
        Move chosen = best_move(
            belief[active], moves, scores, n, depth, skip, &nodes,
            use_minimax ? minimax : expectiminimax);

        assert_same_game(belief[active], &saved_hands, saved_turn, saved_pc,
                         saved_head, saved_tail, seed, game_idx, ply,
                         "best_move mutated Game state");

        if (nodes <= 0) {
            fail(seed, game_idx, ply, "best_move explored 0 nodes");
        }
        int found_idx = -1;
        for (int i = 0; i < n; i++) {
            if (chosen.type == moves[i].type &&
                chosen.play.left == moves[i].play.left &&
                chosen.play.right == moves[i].play.right) {
                found_idx = i;
                break;
            }
        }
        if (found_idx < 0) {
            fail(seed, game_idx, ply, "best_move returned move not in moves[]");
        }
        if (!isfinite(scores[found_idx]) || fabsf(scores[found_idx]) > MAX_PIP_SCORE) {
            fail(seed, game_idx, ply, "best_move score out of finite [-168, 168] bounds");
        }

        // Occasionally pick a random legal move to diversify explored states
        Move to_play = (rng_int(rng, 4) == 0) ? moves[rng_int(rng, n)] : chosen;

        apply_truth_play(&truth, to_play);
        play_move(belief[0], to_play);
        play_move(belief[1], to_play);
        verify_game(belief[0], &truth, 0, seed, game_idx, ply);
        verify_game(belief[1], &truth, 1, seed, game_idx, ply);
    }

    for (int p = 0; p < NP; p++) {
        float ev = endgame_evaluation(belief[p]);
        if (!isfinite(ev) || fabsf(ev) > MAX_PIP_SCORE) {
            fail(seed, game_idx, ply, "endgame_evaluation out of bounds");
        }
        destroy_game(belief[p]);
    }
}

int main(int argc, char **argv) {
    uint64_t seed = 0xD0B1405EEDULL;
    int num_games = 500;
    if (argc >= 2) {
        seed = strtoull(argv[1], NULL, 0);
    }
    if (argc >= 3) {
        num_games = atoi(argv[2]);
    }
    if (seed == 0) seed = 1;

    init_fact();
    Rng rng = { .state = seed };
    for (int g = 0; g < num_games; g++) {
        run_game(&rng, seed, g);
    }
    printf("Native fuzzer passed: %d games (seed=0x%llx)\n",
           num_games, (unsigned long long)seed);
    return 0;
}
