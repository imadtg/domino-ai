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
// Bitmask flags reported by process_absence/expectiminimax/best_move.
#define SEARCH_FLAG_HIT_HORIZON (1 << 0) // depth == 0 reached
#define SEARCH_FLAG_PRUNED (1 << 1)      // pick_loss_evaluation used
#define SEARCH_FLAG_ABORTED (1 << 2)     // get_fallback() interrupted the search

// Below this root-score probability, rare pick branches are estimated with pick_loss_evaluation instead of expanded.
#define PROB_EPS 0.03f

void process_absence(Game *g, Hands *anchor, float *pass_score, float *prob, int n, int depth, int root_turn, float path_prob, float eps, int *nodes, int *flags);
// out_flags is a bitmask of SEARCH_FLAG_* values.
float expectiminimax(Game *g, int depth, int root_turn, float path_prob, float eps, int *nodes, int *out_flags);
// eps is the pick-branch pruning threshold; pass 0.0f for an exact skip=0 solve.
// Negative depth searches infinitely and always uses eps = 0.0f.
// out_flags receives SEARCH_FLAG_* values and may be NULL.
// Zero flags means the search completed an exact solve (no horizon hits, no pruning, not aborted).
Move best_move(Game *g, Move moves[], float scores[], int n, int depth, float eps, int *nodes, int *out_flags);

#ifdef _WIN32
Move iterative_deepening(Game *g, Move moves[], int n);
#endif

#endif
