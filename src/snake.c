#include "snake.h"

void init_snake(Snake *s){
    s->left = -1;
    s->right = -1;
    s->tail_index = DCOUNT;
    s->head_index = DCOUNT - 1;
}

int snake_is_empty(Snake *s){
    return s->left < 0;
}

void print_snake(Snake *snake) {
    printf("Snake: ");
    for(int i = snake->tail_index; i <= snake->head_index; i++){
        printf("[%d|%d]", snake->tiles[i].left, snake->tiles[i].right);
    }
    printf("\n");
}

void add_block(Snake *s, enum Type type, int left, int right) {
    if(snake_is_empty(s)){
        s->tail_index = DCOUNT;
        s->head_index = DCOUNT;
        s->tiles[DCOUNT].left = left;
        s->tiles[DCOUNT].right = right;
        s->left = left;
        s->right = right;
        return;
    }
    switch(type) {
    case LEFT:
        s->tail_index--;
        s->tiles[s->tail_index].left = left;
        s->tiles[s->tail_index].right = right;
        s->left = left;
        break;
    case RIGHT:
        s->head_index++;
        s->tiles[s->head_index].left = left;
        s->tiles[s->head_index].right = right;
        s->right = right;
        break;
    default:
        break;
    }
}

void remove_block(Snake *s, enum Type type) {
    if(s->tail_index == s->head_index){
        init_snake(s);
        return;
    }
    switch(type) {
    case LEFT:
        s->tail_index++;
        s->left = s->tiles[s->tail_index].left;
        break;
    case RIGHT:
        s->head_index--;
        s->right = s->tiles[s->head_index].right;
        break;
    default:
        break;
    }
}
