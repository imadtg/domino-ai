#include "game.h"

double FACTORIAL[DCOUNT + 1];

KEEPALIVE
void init_fact(void) {
    FACTORIAL[0] = 1.0;
    for (int i = 1; i <= DCOUNT; i++) {
        FACTORIAL[i] = FACTORIAL[i - 1] * i;
    }
}

KEEPALIVE
void init_game(Game *g) {
    g->snake.left = -1;
    g->snake.right = -1;
    g->turn = 0;
    g->pass_counter = 0;
    init_hands(&g->hands);
}

int playable_move(const Snake *s, enum Type type, int left, int right) {
    if (snake_is_empty(s))
        return 1;
    switch (type) {
        case LEFT:
            return s->left == right;
        case RIGHT:
            return s->right == left;
        default:
            return 1;
    }
}

int symmetric_non_double_move(const Snake *s, Move move) {
    if (move.play.left == move.play.right)
        return 0;
    if (snake_is_empty(s))
        return 1;
    switch (move.type) {
        case LEFT:
            return s->right == move.play.left;
        case RIGHT:
            return s->left == move.play.right;
        default:
            return 0;
    }
}

int playable_domino(const Snake *s, int left, int right) {
    return snake_is_empty(s)
        || left == s->right || left == s->left
        || right == s->right || right == s->left;
}

int is_passing(const Game *g, int player) {
    uint32_t play_mask = PIP_MASK[g->snake.left] | PIP_MASK[g->snake.right];
    return (g->hands.poss[player] & play_mask) == 0;
}

void print_game(const Game *g) {
    printf("-------------------------------------------------------------\n");
    print_hands(&g->hands);
    print_snake(&g->snake);
    printf("Turn: %d\n", g->turn);
    printf("Pass Counter: %d\n", g->pass_counter);
}

KEEPALIVE
void get_playing_moves(const Game *g, Move moves[MAX_NUM_PLY_MOVE], int *n, int *cant_pass) {
    int count = 0;
    uint32_t pmask = g->hands.poss[g->turn];
    if (snake_is_empty(&g->snake)) {
        *cant_pass = (pmask != 0);
        uint32_t m = pmask;
        while (m) {
            int id = __builtin_ctz(m);
            m &= m - 1;
            moves[count].play.left = TILE_HI[id];
            moves[count].play.right = TILE_LO[id];
            moves[count].type = LEFT;
            count++;
        }
        *n = count;
        return;
    }
    int left = g->snake.left;
    int right = g->snake.right;
    uint32_t multi = hands_multi(&g->hands);
    uint32_t lm = pmask & PIP_MASK[left];
    uint32_t solid_play = lm & ~multi;
    uint32_t m = lm;
    while (m) {
        int id = __builtin_ctz(m);
        m &= m - 1;
        moves[count].play.left = TILE_WEIGHT[id] - left;
        moves[count].play.right = left;
        moves[count].type = LEFT;
        count++;
    }
    if (left != right) {
        uint32_t rm = pmask & PIP_MASK[right];
        solid_play |= (rm & ~multi);
        m = rm;
        while (m) {
            int id = __builtin_ctz(m);
            m &= m - 1;
            moves[count].play.left = right;
            moves[count].play.right = TILE_WEIGHT[id] - right;
            moves[count].type = RIGHT;
            count++;
        }
    }
    *cant_pass = (solid_play != 0);
    *n = count;
}

void get_perfect_picking_moves(const Game *g, Move moves[], int *n) {
    int count = 0;
    if (g->hands.hand_sizes[BONEYARD] == 0) {
        *n = 0;
        return;
    }
    uint32_t m = g->hands.poss[BONEYARD];
    while (m) {
        int id = __builtin_ctz(m);
        m &= m - 1;
        moves[count].perfect_pick.left = TILE_HI[id];
        moves[count].perfect_pick.right = TILE_LO[id];
        moves[count].type = PERFECT_PICK;
        count++;
    }
    *n = count;
}

void get_playable_perfect_picking_moves(const Game *g, Move moves[], int *n) {
    int count = 0;
    if (g->hands.hand_sizes[BONEYARD] == 0) {
        *n = 0;
        return;
    }
    uint32_t m = g->hands.poss[BONEYARD];
    if (!snake_is_empty(&g->snake))
        m &= (PIP_MASK[g->snake.left] | PIP_MASK[g->snake.right]);
    while (m) {
        int id = __builtin_ctz(m);
        m &= m - 1;
        moves[count].perfect_pick.left = TILE_HI[id];
        moves[count].perfect_pick.right = TILE_LO[id];
        moves[count].type = PERFECT_PICK;
        count++;
    }
    *n = count;
}

float pick_unplayable_domino_probability_from_moves(const Game *g, const Move play_perf[], int nplayperf) {
    (void)play_perf;
    (void)nplayperf;
    if (!boneyard_is_pickable(&g->hands))
        return 0.0f;
    uint32_t by = g->hands.poss[BONEYARD];
    uint32_t multi = hands_multi(&g->hands);
    uint32_t unplay_mask = snake_is_empty(&g->snake)
        ? 0u
        : ~(PIP_MASK[g->snake.left] | PIP_MASK[g->snake.right]);
    int n_solid = popcnt28((by & ~multi) & unplay_mask);
    int n_liquid = popcnt28((by & multi) & unplay_mask);
    return pick_unplayable_domino_probability(g, n_solid, n_liquid);
}

float pick_unplayable_domino_probability(const Game *g, int n_solid, int n_liquid) {
    if (!boneyard_is_pickable(&g->hands))
        return 0.0f;
    int by_size = g->hands.hand_sizes[BONEYARD];
    float solid_prob = (float)n_solid / by_size;
    float liquid_prob = 0.0f;
    uint32_t by = g->hands.poss[BONEYARD];
    uint32_t multi = hands_multi(&g->hands);
    int by_liq = popcnt28(by & multi);
    if (by_liq != 0) {
        int by_sol = popcnt28(by & ~multi);
        liquid_prob = (float)(n_liquid * (by_size - by_sol)) / (by_liq * by_size);
    }
    return liquid_prob + solid_prob;
}

float pass_probability_from_num_moves(const Game *g, int n) {
    if (snake_is_empty(&g->snake))
        return 0.0f;
    int left = g->snake.left;
    int right = g->snake.right;
    int dup = (left != right && possible_possession(g->turn, &g->hands, right, left));
    return pass_probability(g, n - dup);
}

float pass_probability(const Game *g, int n) {
    if (n <= 0)
        return 1.0f;
    uint32_t p = g->hands.poss[g->turn];
    uint32_t multi = hands_multi(&g->hands);
    int ssz = popcnt28(p & ~multi);
    int lsz = popcnt28(p & multi);
    int k = (int)g->hands.hand_sizes[g->turn] - ssz;
    int m = lsz - n;
    if (k > m)
        return 0.0f;
    return (float)((FACTORIAL[m] / FACTORIAL[m - k]) * (FACTORIAL[m + n - k] / FACTORIAL[m + n]));
}

void play_move(Game *g, Move move) {
    snake_play(&g->snake, move.type, move.play.left, move.play.right);
    uint32_t bit = TILE_BIT[move.play.left][move.play.right];
    uint32_t multi = hands_multi(&g->hands);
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

void unplay_move(Game *g, Snake prev_snake, const Hands *prev, int prev_pc) {
    g->snake = prev_snake;
    g->turn ^= 1;
    g->hands = *prev;
    g->pass_counter = prev_pc;
}

void absent(Game *g) {
    uint32_t play_mask = PIP_MASK[g->snake.left] | PIP_MASK[g->snake.right];
    g->hands.poss[g->turn] &= ~(play_mask & hands_multi(&g->hands));
}

void absence_event(Game *g) {
    absent(g);
    emit_collapse(&g->hands);
}

void undo_absence_event(Game *g, const Hands *prev) {
    g->hands = *prev;
}

KEEPALIVE
void pass(Game *g) {
    absent(g);
    emit_collapse(&g->hands);
    g->turn ^= 1;
    g->pass_counter++;
}

void undo_pass(Game *g, const Hands *prev) {
    g->turn ^= 1;
    g->pass_counter--;
    g->hands = *prev;
}

void perfect_pick(Game *g, Move move) {
    uint32_t multi = hands_multi(&g->hands);
    if (g->hands.poss[g->turn] & multi) {
        uint32_t play_mask = PIP_MASK[g->snake.left] | PIP_MASK[g->snake.right];
        g->hands.poss[g->turn] &= ~(play_mask & multi);
    }
    uint32_t bit = TILE_BIT[move.perfect_pick.left][move.perfect_pick.right];
    uint32_t keep = ~bit;
    g->hands.poss[0] &= keep;
    g->hands.poss[1] &= keep;
    g->hands.poss[2] &= keep;
    g->hands.poss[g->turn] |= bit;
    g->hands.hand_sizes[g->turn]++;
    g->hands.hand_sizes[BONEYARD]--;
    emit_collapse(&g->hands);
}

void undo_perfect_pick(Game *g, const Hands *prev) {
    g->hands = *prev;
}

void imperfect_pick(Game *g, Move move) {
    uint32_t play_mask = PIP_MASK[g->snake.left] | PIP_MASK[g->snake.right];
    uint32_t multi = hands_multi(&g->hands);
    g->hands.poss[g->turn] = (g->hands.poss[g->turn] & ~(play_mask & multi))
                           | (g->hands.poss[BONEYARD] & ~play_mask);
    g->hands.hand_sizes[g->turn] = (uint8_t)(g->hands.hand_sizes[g->turn] + move.imperfect_pick.count);
    g->hands.hand_sizes[BONEYARD] = (uint8_t)(g->hands.hand_sizes[BONEYARD] - move.imperfect_pick.count);
    emit_collapse(&g->hands);
}

void undo_imperfect_pick(Game *g, const Hands *prev) {
    g->hands = *prev;
}

KEEPALIVE
int over(const Game *g) {
    return g->pass_counter == NP
        || g->hands.hand_sizes[0] == 0
        || g->hands.hand_sizes[1] == 0;
}
