#include "snake.h"

void init_snake(Snake *s){
    s->left = -1;
    s->right = -1;
}

int snake_is_empty(Snake *s){
    return s->left < 0;
}
