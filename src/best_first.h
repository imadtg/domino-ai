#ifndef BEST_FIRST_H
#define BEST_FIRST_H
#include "game.h"
#include "move.h"

void bf_init(Game *g, const Move moves[], int n);
int bf_step(int max_expansions);
Move bf_best_move(float *out_score, int *out_nodes, int *out_pruned, int *out_hit_horizon);

#endif
