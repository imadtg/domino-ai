#ifndef GAME_H
#define GAME_H
#include "domino.h"
#include "move.h"
#include "snake.h"
#include "hands.h"

typedef struct Game {
    Hands hands;
    int turn;
    int pass_counter;
    Snake snake;
} Game;

// Factorials used in pass_probability
extern double FACTORIAL[DCOUNT + 1];

// Game initialization
void init_game(Game *g);

// Functions for checking if a domino can be played
uint32_t snake_play_mask(Snake *s);
int playable_move(Snake *s, enum Type type, int left, int right);
int symmetric_non_double_move(Snake *s, Move move);
int playable_domino(Snake *s, int left, int right);

int is_passing(Game *g, int player);

typedef struct {
    uint32_t left;
    uint32_t right;
} PlayableTiles;

// Functions for printing the game and getting possible moves
void print_game(Game *g);
PlayableTiles get_playable_tiles(Game *g);
void get_playing_moves(Game *g, Move moves[MAX_NUM_PLY_MOVE], int *n, int *cant_pass);
void get_perfect_picking_moves(Game *g, Move moves[], int *n);
void get_playable_perfect_picking_moves(Game *g, Move moves[], int *n);

// Functions for calculating pick probability
float pick_unplayable_domino_probability_from_moves(Game *g, Move play_perf[], int nplayperf);
float pick_unplayable_domino_probability(Game *g, int n_solid, int n_liquid);

// Functions for calculating pass probability
float pass_probability_from_num_moves(Game *g, int n);
float pass_probability(Game *g, int n);

// Functions for playing and unplaying a move
void play_tile(Game *g, uint32_t bit, enum Type side, int new_end);
void play_move(Game *g, Move move);
void unplay_move(Game *g, Snake prev_snake, Hands *prev, int prev_pc);

void absent(Game *g);
void absence_event(Game *g);
void undo_absence_event(Game *g, Hands *prev);

void pass(Game *g);
void undo_pass(Game *g, Hands *prev);

void perfect_pick(Game *g, Move move);
void undo_perfect_pick(Game *g, Hands *prev);

void imperfect_pick(Game *g, Move move);
void undo_imperfect_pick(Game *g, Hands *prev);

int over(Game *g);

#endif