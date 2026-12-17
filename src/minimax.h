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
// out_refine is set when pruning occurred without hitting the horizon; rerun with prune=0.
// out_exact is set when the search completed exactly (no horizon, no pruning, not aborted).
// out_refine and out_exact may be NULL.
Move best_move(Game *g, Move moves[], float scores[], int n, int depth, int prune, int *nodes, int *out_refine, int *out_exact);

#ifdef _WIN32
Move iterative_deepening(Game *g, Move moves[], int n);
#endif

#endif
