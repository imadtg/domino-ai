#include "snake.h"
#include <stdio.h>

void print_snake(const Snake *snake) {
    if (snake_is_empty(snake)) {
        printf("Snake: (empty)\n");
    } else {
        printf("Snake: [%d|...|%d]\n", snake->left, snake->right);
    }
}
