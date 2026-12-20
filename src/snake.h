#ifndef SNAKE_H
#define SNAKE_H
#include <stdint.h>
#include "move.h"

typedef struct {
    int8_t left;
    int8_t right;
} Snake;

static inline int snake_is_empty(const Snake *s) {
    return s->left < 0;
}

static inline void snake_play(Snake *s, enum Type type, int left, int right) {
    if (s->left < 0) {
        s->left = (int8_t)left;
        s->right = (int8_t)right;
    } else if (type == LEFT) {
        s->left = (int8_t)left;
    } else if (type == RIGHT) {
        s->right = (int8_t)right;
    }
}

void print_snake(const Snake *snake);

#endif
