#ifndef MINIMAX_H
#define MINIMAX_H
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif
#include "move.h"
#include "game.h"


#ifdef _WIN32
WINBOOL interrupt_search(DWORD ctrl_type);
#endif
float max(float x, float y);
float min(float x, float y);
float endgame_evaluation(Game *g);
float heuristic_evaluation(Game *g);
float pick_loss_evaluation(Game *g);
void process_absence(Game *g, Hands *anchor, float *pass_score, float *prob, int n, int depth, int skip, int root_turn, int *nodes);
float expectiminimax(Game *g, int depth, int skip, int root_turn, int *nodes);
Move best_move(Game *g, Move moves[], float scores[], int n, int depth, int skip, int *nodes);

#ifdef _WIN32
Move iterative_deepening(Game *g, Move moves[], int n, int skip);
#endif

#endif
