#ifndef SNAKE_H
#define SNAKE_H
#include "cst.h"

typedef struct {
    int left;
    int right;
} Snake;

void init_snake(Snake *s);
int snake_is_empty(Snake *s);
void print_snake(Snake *snake);

#endif
