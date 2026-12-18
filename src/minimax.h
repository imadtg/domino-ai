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
// prune: 1 = use the default rare-pick cutoff, 0 = expand every pick.
// Negative depth searches infinitely and always expands every pick.
// pruned is set when pick pruning was used; hit_horizon is set when depth 0 was reached.
// Either may be NULL. Aborts are reported by get_fallback().
Move best_move(Game *g, Move moves[], float scores[], int n, int depth, int prune, int *nodes, int *pruned, int *hit_horizon);

#ifdef _WIN32
Move iterative_deepening(Game *g, Move moves[], int n);
#endif

#endif
