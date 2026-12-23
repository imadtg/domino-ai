#include "game.h"

double FACTORIAL[DCOUNT + 1];

static __attribute__((constructor))
void init_fact(){
    FACTORIAL[0] = 1.0;
    for(int i = 1; i <= DCOUNT; i++){
        FACTORIAL[i] = FACTORIAL[i-1] * i;
    }
}

// initialize a game
KEEPALIVE
void init_game(Game *g) {
    init_snake(&g->snake);
    g->pass_counter = 0;
    init_hands(&g->hands);
}

uint32_t snake_play_mask(Snake *s){
    return PIP_MASK[s->left] | PIP_MASK[s->right];
}

int playable_move(Snake *s, enum Type type, int left, int right) {
    if(snake_is_empty(s))
        return 1;
    switch(type) {
        case LEFT:
            return s->left == right;
        case RIGHT:
            return s->right == left;
        default:
            return 1;
    }
}

int symmetric_non_double_move(Snake *s, Move move) { // tests whether this move can be played on both sides as is and isn't a double.
    if(move.play.left == move.play.right)
        return 0;
    if(snake_is_empty(s))
        return 1;
    switch(move.type) {
        case LEFT:
            return s->right == move.play.left;
        case RIGHT:
            return s->left == move.play.right;
        default:
            return 0;
    }
}

int playable_domino(Snake *s, int left, int right) {
    return snake_is_empty(s) || left == s->right || left == s->left \
            || right == s->right || right == s->left;
}

int is_passing(Game *g, int player){ // test whether a player will pass if given the turn for certain
    return (g->hands.possible[player] & snake_play_mask(&g->snake)) == 0;
}

void print_game(Game *g){
    printf("-------------------------------------------------------------\n");
    // print the hands then the snake.
    print_hands(&g->hands);
    print_snake(&g->snake);
    // print whose turn it is and the pass counter. also print possible_move moves for the current player.
    printf("Turn: %d\n", g->turn);
    printf("Pass Counter: %d\n", g->pass_counter);
}

void get_playable_tiles(Game *g, uint32_t *left, uint32_t *right){
    uint32_t hand_mask = g->hands.possible[g->turn];
    if(snake_is_empty(&g->snake)){
        *left = hand_mask;
        *right = 0;
        return;
    }
    int left_end = g->snake.left;
    int right_end = g->snake.right;
    *left = hand_mask & PIP_MASK[left_end];
    *right = (left_end != right_end) ? (hand_mask & PIP_MASK[right_end]) : 0;
}

KEEPALIVE
void get_playing_moves(Game *g, Move moves[MAX_NUM_PLY_MOVE], int *n, int *cant_pass){
    *n = 0;
    uint32_t left_tiles, right_tiles;
    get_playable_tiles(g, &left_tiles, &right_tiles);
    if(snake_is_empty(&g->snake)){
        *cant_pass = (left_tiles != 0);
        uint32_t remaining = left_tiles;
        while(remaining){
            int tile_id = __builtin_ctz(remaining);
            remaining &= remaining - 1;
            moves[*n].play.left = TILE_HIGH[tile_id];
            moves[*n].play.right = TILE_LOW[tile_id];
            moves[*n].type = LEFT;
            (*n)++;
        }
        return;
    }
    int left = g->snake.left;
    int right = g->snake.right;
    uint32_t remaining = left_tiles;
    while(remaining){
        int tile_id = __builtin_ctz(remaining);
        remaining &= remaining - 1;
        moves[*n].play.left = TILE_WEIGHT[tile_id] - left;
        moves[*n].play.right = left;
        moves[*n].type = LEFT;
        (*n)++;
    }
    remaining = right_tiles;
    while(remaining){
        int tile_id = __builtin_ctz(remaining);
        remaining &= remaining - 1;
        moves[*n].play.left = right;
        moves[*n].play.right = TILE_WEIGHT[tile_id] - right;
        moves[*n].type = RIGHT;
        (*n)++;
    }
    uint32_t all_liquid = all_liquid_tiles(&g->hands);
    *cant_pass = ((left_tiles | right_tiles) & ~all_liquid) != 0;
}

void get_perfect_picking_moves(Game *g, Move moves[], int *n){
    *n = 0;
    if(g->hands.hand_sizes[BONEYARD] == 0)
        return;
    uint32_t remaining = g->hands.possible[BONEYARD];
    while(remaining){
        int tile_id = __builtin_ctz(remaining);
        remaining &= remaining - 1;
        moves[*n].perfect_pick.left = TILE_HIGH[tile_id];
        moves[*n].perfect_pick.right = TILE_LOW[tile_id];
        moves[*n].type = PERFECT_PICK;
        (*n)++;
    }
}

void deb(Game *g){
    int n;
    Move perf[30];
    get_playable_perfect_picking_moves(g, perf, &n);
}

void get_playable_perfect_picking_moves(Game *g, Move moves[], int *n){
    *n = 0;
    if(g->hands.hand_sizes[BONEYARD] == 0)
        return;
    uint32_t remaining = g->hands.possible[BONEYARD];
    if(!snake_is_empty(&g->snake))
        remaining &= snake_play_mask(&g->snake);
    while(remaining){
        int tile_id = __builtin_ctz(remaining);
        remaining &= remaining - 1;
        moves[*n].perfect_pick.left = TILE_HIGH[tile_id];
        moves[*n].perfect_pick.right = TILE_LOW[tile_id];
        moves[*n].type = PERFECT_PICK;
        (*n)++;
    }
}

float pick_unplayable_domino_probability_from_moves(Game *g, Move play_perf[], int nplayperf){
    if(!boneyard_is_pickable(&g->hands))
        return 0.0f;
    uint32_t unplayable_mask = snake_is_empty(&g->snake) ? 0 : ~snake_play_mask(&g->snake);
    int n_solid = __builtin_popcount(solid_mask(BONEYARD, &g->hands) & unplayable_mask);
    int n_liquid = __builtin_popcount(liquid_mask(BONEYARD, &g->hands) & unplayable_mask);
    return pick_unplayable_domino_probability(g, n_solid, n_liquid);
}

float pick_unplayable_domino_probability(Game *g, int n_solid, int n_liquid){ // takes how many unplayable dominoes in each group of the boneyard
    if(!boneyard_is_pickable(&g->hands))
        return 0.0f;
    int boneyard_size = g->hands.hand_sizes[BONEYARD];
    float solid_prob = (float) n_solid / boneyard_size;
    float liquid_prob = 0.0f;
    int boneyard_liquid = liquid_size(BONEYARD, &g->hands);
    if(boneyard_liquid != 0){
        int boneyard_solid = solid_size(BONEYARD, &g->hands);
        liquid_prob = (float) (n_liquid * (boneyard_size - boneyard_solid)) / (boneyard_liquid * boneyard_size);
    }
    return liquid_prob + solid_prob;
}

float pass_probability_from_num_moves(Game *g, int n){
    if(snake_is_empty(&g->snake))
        return 0.0f;
    int left = g->snake.left;
    int right = g->snake.right;
    return pass_probability(g, n - (left != right && possible_possession(g->turn, &g->hands, right, left)));
}

float pass_probability(Game *g, int n){ // n is the number of distinct playable dominoes by the player
    if(n <= 0)
        return 1.0f;
    int k = g->hands.hand_sizes[g->turn] - solid_size(g->turn, &g->hands); // number of unknown dominoes
    int m = liquid_size(g->turn, &g->hands) - n; // number of unknown dominoes that are not playable
    if(k > m)
        return 0.0f;
    return (float) ((FACTORIAL[m] / FACTORIAL[m-k]) * (FACTORIAL[m + n - k] / FACTORIAL[m + n]));
}


void play_tile(Game *g, uint32_t bit, enum Type side, int new_end){
    if(side == LEFT)
        g->snake.left = new_end;
    else
        g->snake.right = new_end;
    uint32_t all_liquid = all_liquid_tiles(&g->hands);
    clear_tile_bit(&g->hands, bit);
    g->hands.hand_sizes[g->turn]--;
    if(all_liquid & bit)
        emit_collapse(&g->hands);
    g->turn = (g->turn + 1) % NP;
    g->pass_counter = 0;
}

void play_move(Game *g, Move move){
    uint32_t bit = TILE_BIT[move.play.left][move.play.right];
    if(snake_is_empty(&g->snake)){
        g->snake.left = move.play.left;
        g->snake.right = move.play.right;
        play_tile(g, bit, LEFT, move.play.left);
        return;
    }
    int new_end = (move.type == LEFT) ? move.play.left : move.play.right;
    play_tile(g, bit, move.type, new_end);
}

void unplay_move(Game *g, Snake prev_snake, Hands *prev, int prev_pc){
    g->snake = prev_snake;
    g->turn = (g->turn - 1 + NP) % NP;
    g->hands = *prev;
    g->pass_counter = prev_pc;
}

// this is a bad name
void absent(Game *g){ // this makes all playable dominoes not in this hand, used in passes and imperfect picks
    g->hands.possible[g->turn] &= ~snake_play_mask(&g->snake);
}

void absence_event(Game *g){
    absent(g);
    emit_collapse(&g->hands);
}

void undo_absence_event(Game *g, Hands *prev){ // this needs an anchor to undo the function above, but kept here if implementation changes.
    g->hands = *prev;
}

KEEPALIVE
void pass(Game *g){
    absent(g);
    emit_collapse(&g->hands);
    g->turn = (g->turn + 1) % NP;
    g->pass_counter++;
}

void undo_pass(Game *g, Hands *prev){
    g->turn = (g->turn - 1 + NP) % NP;
    g->pass_counter--;
    g->hands = *prev;
}

void perfect_pick(Game *g, Move move){
    if(!hand_is_solid(g->turn, &g->hands))
        absent(g);
    uint32_t bit = TILE_BIT[move.perfect_pick.left][move.perfect_pick.right];
    clear_tile_bit(&g->hands, bit);
    g->hands.possible[g->turn] |= bit;

    g->hands.hand_sizes[g->turn]++;
    g->hands.hand_sizes[BONEYARD]--;
    emit_collapse(&g->hands);
}

void undo_perfect_pick(Game *g, Hands *prev){
    g->hands = *prev;
}

void imperfect_pick(Game *g, Move move){
    absent(g);
    g->hands.possible[g->turn] |= g->hands.possible[BONEYARD] & ~snake_play_mask(&g->snake);
    g->hands.hand_sizes[g->turn] += move.imperfect_pick.count;
    g->hands.hand_sizes[BONEYARD] -= move.imperfect_pick.count;
    emit_collapse(&g->hands);
}

void undo_imperfect_pick(Game *g, Hands *prev){
    g->hands = *prev;
}

KEEPALIVE
int over(Game *g){
    if(g->pass_counter == NP)
        return 1;
    for(int i = 0; i < NP; i++){
        if(g->hands.hand_sizes[i] == 0)
            return 1;
    }
    return 0;
}
