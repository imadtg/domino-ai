#ifndef SNAKE_H
#define SNAKE_H
#include <stdint.h>
#include "cst.h"
#include "move.h"

typedef struct {
    int8_t left;
    int8_t right;
    int8_t tail_idx;
    int8_t head_idx;
    int8_t tiles[DCOUNT * 2][2]; // maintained by top-level play_move/unplay_move for print_snake
} Snake;

static inline void init_snake(Snake *s){
    s->left = -1;
    s->right = -1;
    s->tail_idx = DCOUNT;
    s->head_idx = DCOUNT - 1;
}

static inline int snake_is_empty(Snake *s){
    return s->left < 0;
}

void print_snake(Snake *snake);
void add_block(Snake *s, enum Type type, int left, int right);
void remove_block(Snake *s, enum Type type);

#endif
