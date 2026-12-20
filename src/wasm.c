// this is a file only used to expose some utility functions to be able to use with wasm output of emcc
// this file should only appear if compiled with emcc
#ifdef __EMSCRIPTEN__
#include <stdlib.h>
#include <string.h>
#include <float.h>
#include "game.h"
#include "minimax.h"
#include "best_first.h"

KEEPALIVE
int get_number_of_players(){
    return NP;
}

KEEPALIVE
int get_pips(){
    return PIPS;
}

KEEPALIVE
int get_boneyard(){
    return BONEYARD;
}

KEEPALIVE
Game *alloc_game(){
    return calloc(1, sizeof(Game));
}

KEEPALIVE
void free_game(Game *game){
    if(!game)
        return;
    for(int i = 0; i < PIPS; i++){
        for(int j = 0; j < PIPS; j++){
            free(game->block_set[i][j]);
        }
    }
    free(game);
}

KEEPALIVE
Hands *get_hands(Game *game){
    return &game->hands;
}

KEEPALIVE
void set_hand_size(Game *game, int player, int size){
    game->hands.hand_sizes[player] = size;
}

KEEPALIVE
void set_turn(Game *game, int player){
    game->turn = player;
}

KEEPALIVE
int get_turn(Game *game){
    return game->turn;
}

KEEPALIVE
int *alloc_int(){ // yes, i don't know of a better way...
    return malloc(sizeof(int));
}

KEEPALIVE
int deref_int(int *ptr){
    return *ptr;
}

KEEPALIVE 
float *alloc_float(){
    return malloc(sizeof(float));
}

KEEPALIVE
float deref_float(float *ptr){
    return *ptr;
}

KEEPALIVE
Move *alloc_max_move_arr(){
    return malloc(sizeof(Move) * DCOUNT);
}

KEEPALIVE
Move *alloc_move(){
    return malloc(sizeof(Move));
}

KEEPALIVE
int get_hand_size(Game *game, int player){
    return game->hands.hand_sizes[player];
}

KEEPALIVE
void play_move_by_pointer(Game *game, Move *move){
    play_move(game, *move);
}

KEEPALIVE
void perfect_pick_by_pointer(Game *game, Move *move){
    perfect_pick(game, *move);
}

KEEPALIVE
void imperfect_pick_by_pointer(Game *game, Move *move){
    imperfect_pick(game, *move);
}

KEEPALIVE
void populate_move_from_components(Move *move, enum Type type, int left, int right){
    move->type = type;
    move->play.left = left;
    move->play.right = right;
}

KEEPALIVE
void populate_imperfect_picking_move(Move *move, int amount){
    move->type = IMPERFECT_PICK;
    move->imperfect_pick.count = amount;
}

KEEPALIVE
void populate_move_by_ai(Game *game, Move *move, Move moves[], int n, int depth, int prune, float *score, int *nodes, int *pruned, int *hit_horizon){
    if(n <= 0){
        *nodes = 0;
        *score = 0.0f;
        *pruned = 0;
        *hit_horizon = 0;
        return;
    }
    float scores[n];
    *nodes = 0;
    *score = 0.0f;
    Move best = best_move(game, moves, scores, n, depth, prune, nodes, pruned, hit_horizon);
    for(int i = 0; i < n; i++){
        if(best.play.left == moves[i].play.left && best.play.right == moves[i].play.right && best.type == moves[i].type){
            *score = scores[i];
            break;
        }
    }
    *move = best;
}

KEEPALIVE
void bf_start_search(Game *game, Move moves[], int n){
    bf_init(game, moves, n);
}

KEEPALIVE
int bf_step_search(int max_expansions, Move *move, float *score, int *nodes, int *pruned, int *hit_horizon){
    int solved = bf_step(max_expansions);
    *move = bf_best_move(score, nodes, pruned, hit_horizon);
    return solved;
}

KEEPALIVE
int get_left_of_move(Move *move){
    return move->play.left;
}

KEEPALIVE
int get_right_of_move(Move *move){
    return move->play.right;
}

KEEPALIVE
int get_type_of_move(Move *move){
    return move->type;
}

KEEPALIVE
enum Type get_LEFT(){
    return LEFT;
}

KEEPALIVE
enum Type get_RIGHT(){
    return RIGHT;
}

KEEPALIVE
enum Type get_PERFECT_PICK(){
    return PERFECT_PICK;
}

KEEPALIVE
void free_ptr(void *ptr){
    free(ptr);
}

#endif
