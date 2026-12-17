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
void process_absence(Game *g, Hands *anchor, float *pass_score, float *prob, int n, int depth, int root_turn, float path_prob, float eps, int *nodes, int *flags);
// out_flags: bit 0 = hit_horizon (depth == 0 reached), bit 1 = pruned (pick_loss_evaluation used)
float expectiminimax(Game *g, int depth, int root_turn, float path_prob, float eps, int *nodes, int *out_flags);
Move best_move(Game *g, Move moves[], float scores[], int n, int depth, int *nodes);

extern int g_last_search_exact;

#ifdef _WIN32
Move iterative_deepening(Game *g, Move moves[], int n);
#endif

#endif
