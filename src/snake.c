#include "snake.h"

void print_snake(Snake *snake) {
    printf("Snake: ");
    for(int i = snake->tail_idx; i <= snake->head_idx; i++){
        printf("[%d|%d]", snake->tiles[i].left, snake->tiles[i].right);
    }
    printf("\n");
}

void add_block(Snake *s, enum Type type, int left, int right) {
    if(snake_is_empty(s)){
        s->tail_idx = DCOUNT;
        s->head_idx = DCOUNT;
        s->tiles[DCOUNT].left = left;
        s->tiles[DCOUNT].right = right;
        s->left = left;
        s->right = right;
        return;
    }
    switch(type) {
    case LEFT:
        s->tail_idx--;
        s->tiles[s->tail_idx].left = left;
        s->tiles[s->tail_idx].right = right;
        s->left = left;
        break;
    case RIGHT:
        s->head_idx++;
        s->tiles[s->head_idx].left = left;
        s->tiles[s->head_idx].right = right;
        s->right = right;
        break;
    default:
        break;
    }
}

void remove_block(Snake *s, enum Type type) {
    if(s->tail_idx == s->head_idx){
        init_snake(s);
        return;
    }
    switch(type) {
    case LEFT:
        s->tail_idx++;
        s->left = s->tiles[s->tail_idx].left;
        break;
    case RIGHT:
        s->head_idx--;
        s->right = s->tiles[s->head_idx].right;
        break;
    default:
        break;
    }
}
