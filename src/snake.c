#include "snake.h"

void print_snake(Snake *snake) {
    printf("Snake: ");
    for(int i = snake->tail_idx; i <= snake->head_idx; i++){
        printf("[%d|%d]", snake->tiles[i][0], snake->tiles[i][1]);
    }
    printf("\n");
}

void add_block(Snake *s, enum Type type, int left, int right) {
    if(snake_is_empty(s)){
        s->tail_idx = DCOUNT;
        s->head_idx = DCOUNT;
        s->tiles[DCOUNT][0] = (int8_t)left;
        s->tiles[DCOUNT][1] = (int8_t)right;
        s->left = (int8_t)left;
        s->right = (int8_t)right;
        return;
    }
    switch(type) {
    case LEFT:
        s->tail_idx--;
        s->tiles[s->tail_idx][0] = (int8_t)left;
        s->tiles[s->tail_idx][1] = (int8_t)right;
        s->left = (int8_t)left;
        break;
    case RIGHT:
        s->head_idx++;
        s->tiles[s->head_idx][0] = (int8_t)left;
        s->tiles[s->head_idx][1] = (int8_t)right;
        s->right = (int8_t)right;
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
        s->left = s->tiles[s->tail_idx][0];
        break;
    case RIGHT:
        s->head_idx--;
        s->right = s->tiles[s->head_idx][1];
        break;
    default:
        break;
    }
}
