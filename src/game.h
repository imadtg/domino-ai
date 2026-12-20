#ifndef GAME_H
#define GAME_H
#include "domino.h"
#include "move.h"
#include "snake.h"
#include "hands.h"

typedef struct Game {
    Hands hands;
    Snake snake;
    int turn;
    int pass_counter;
} Game;

void init_fact(void);
extern double FACTORIAL[DCOUNT + 1];

void init_game(Game *g);

int playable_move(const Snake *s, enum Type type, int left, int right);
int symmetric_non_double_move(const Snake *s, Move move);
int playable_domino(const Snake *s, int left, int right);

int is_passing(const Game *g, int player);

void print_game(const Game *g);
void get_playing_moves(const Game *g, Move moves[MAX_NUM_PLY_MOVE], int *n, int *cant_pass);
void get_perfect_picking_moves(const Game *g, Move moves[], int *n);
void get_playable_perfect_picking_moves(const Game *g, Move moves[], int *n);

float pick_unplayable_domino_probability_from_moves(const Game *g, const Move play_perf[], int nplayperf);
float pick_unplayable_domino_probability(const Game *g, int n_solid, int n_liquid);

float pass_probability_from_num_moves(const Game *g, int n);
float pass_probability(const Game *g, int n);

void play_move(Game *g, Move move);
void unplay_move(Game *g, Snake prev_snake, const Hands *prev, int prev_pc);

void absent(Game *g);
void absence_event(Game *g);
void undo_absence_event(Game *g, const Hands *prev);

void pass(Game *g);
void undo_pass(Game *g, const Hands *prev);

void perfect_pick(Game *g, Move move);
void undo_perfect_pick(Game *g, const Hands *prev);

void imperfect_pick(Game *g, Move move);
void undo_imperfect_pick(Game *g, const Hands *prev);

int over(const Game *g);

#endif
