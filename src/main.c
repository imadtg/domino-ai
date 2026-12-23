#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <float.h>
#include "game.h"
#include "minimax.h"

typedef struct {
    Domino tiles[DCOUNT * 2];
    int tail_index;
    int head_index;
} CliSnake;

void cli_snake_init(CliSnake *snake){
    snake->tail_index = DCOUNT;
    snake->head_index = DCOUNT - 1;
}

void cli_snake_add(CliSnake *snake, Move move){
    if(snake->tail_index > snake->head_index){
        snake->tail_index = DCOUNT;
        snake->head_index = DCOUNT;
        snake->tiles[DCOUNT] = move.play;
        return;
    }
    if(move.type == LEFT)
        snake->tiles[--snake->tail_index] = move.play;
    else if(move.type == RIGHT)
        snake->tiles[++snake->head_index] = move.play;
}

void cli_print_game(Game *g, CliSnake *snake){
    printf("-------------------------------------------------------------\n");
    print_hands(&g->hands);
    printf("Snake: ");
    for(int i = snake->tail_index; i <= snake->head_index; i++){
        printf("[%d|%d]", snake->tiles[i].left, snake->tiles[i].right);
    }
    printf("\n");
    printf("Turn: %d\n", g->turn);
    printf("Pass Counter: %d\n", g->pass_counter);
}

void start(){
    Game *g = malloc(sizeof(Game));
    CliSnake cli_snake;
    init_game(g);
    cli_snake_init(&cli_snake);
    get_hand_sizes(&g->hands);
    get_hand(&g->hands, SELF);
    printf("Game starts with turn : ");
    fflush(stdout);
    scanf("%d", &g->turn);
    int n, nplypck, npck, cant_pass, ai_play, depth;
    float unplayable_prob, pass_prob;
    Move moves[DCOUNT], playable_picking_moves[DCOUNT], picking_moves[DCOUNT], move;
    do {
        cli_print_game(g, &cli_snake);
        get_playing_moves(g, moves, &n, &cant_pass);
        print_playing_moves(moves, n);
        printf("%d moves\n", n);
        get_playable_perfect_picking_moves(g, playable_picking_moves, &nplypck);
        get_perfect_picking_moves(g, picking_moves, &npck);
        pass_prob = pass_probability_from_num_moves(g, n);
        print_picking_moves(picking_moves, npck);
        print_picking_moves(playable_picking_moves, nplypck);
        printf("pass prob = %f\n", pass_prob);
        unplayable_prob = pick_unplayable_domino_probability_from_moves(g, playable_picking_moves, nplypck);
        printf("unplayable pick prob = %f\n", unplayable_prob);
        if(cant_pass) printf("cant pass\n");
        if(n == 0){
            if(boneyard_is_pickable(&g->hands)){
                if(is_passing(g, BONEYARD) && (hand_is_solid(BONEYARD, &g->hands) || g->turn != SELF)){
                    Move pick_all_of_boneyard;
                    pick_all_of_boneyard.type = IMPERFECT_PICK;
                    pick_all_of_boneyard.imperfect_pick.count = g->hands.hand_sizes[BONEYARD];
                    imperfect_pick(g, pick_all_of_boneyard);
                    continue;
                }
                else if(hand_is_solid(BONEYARD, &g->hands) && g->hands.hand_sizes[BONEYARD] == 1 && npck == 1){
                    perfect_pick(g, picking_moves[0]);
                    continue;
                }
            } else {
                pass(g);
                continue;
            }
        } else if (cant_pass && n == 1){
            play_move(g, moves[0]);
            cli_snake_add(&cli_snake, moves[0]);
            continue;
        }
        if(!cant_pass && n == 0)
            printf("give move type (perf pick = %d, imp pick = %d, pass = %d): ", PERFECT_PICK, IMPERFECT_PICK, PASS);
        else if(!cant_pass)
            printf("give move type (left = %d, right = %d, perf pick = %d, imp pick = %d, pass = %d)(AI = -1): ", LEFT, RIGHT, PERFECT_PICK, IMPERFECT_PICK, PASS);
        else
            printf("give move type (left = %d, right = %d)(AI = -1): ", LEFT, RIGHT);
        int move_type;
        scanf("%d", &move_type);
        move.type = (enum Type)move_type;
        switch(move_type){
        case LEFT:
        case RIGHT:
            scanf("%d %d", &move.play.left, &move.play.right);
            if(playable_move(&g->snake, move.type, move.play.left, move.play.right) && possible_possession(g->turn, &g->hands, move.play.left, move.play.right)){
                play_move(g, move);
                cli_snake_add(&cli_snake, move);
            } else {
                printf("invalid move\n");
            }
            break;
        case PERFECT_PICK:
            if(cant_pass || !boneyard_is_pickable(&g->hands)){
                fflush(stdin);
                printf("invalid move\n");
                break;
            }
            scanf("%d %d", &move.perfect_pick.left, &move.perfect_pick.right);
            if(possible_possession(BONEYARD, &g->hands, move.perfect_pick.left, move.perfect_pick.right))
                perfect_pick(g, move);
            else
                printf("invalid move\n");
            break;
        case IMPERFECT_PICK:
            if(cant_pass || !boneyard_is_pickable(&g->hands)){
                fflush(stdin);
                printf("invalid move\n");
                break;
            }
            scanf("%d", &move.imperfect_pick.count);
            if(move.imperfect_pick.count > 0 && move.imperfect_pick.count <= g->hands.hand_sizes[BONEYARD])
                imperfect_pick(g, move);
            else
                printf("invalid move\n");
            break;
        case PASS:
            if(cant_pass){
                printf("invalid move\n");
                break;
            }
            pass(g);
            break;
        case -1: // AI move, don't know if i should enumerate in enum Move.
            if(n == 0){
                fflush(stdin);
                printf("no moves to choose AI move from\n");
                break;
            }
            printf("give depth of search (0 is iterative deepening (windows only), negative is infinite): ");
            scanf("%d", &depth);
            #ifdef _WIN32
            if(depth != 0) move = best_move(g, moves, NULL, n, depth, 1, NULL, NULL, NULL);
            else move = iterative_deepening(g, moves, n);
            #else
            if(depth == 0){
                printf("iterative deepening is only available in windows\n");
                break;
            }
            move = best_move(g, moves, NULL, n, depth, 1, NULL, NULL, NULL);
            #endif

            printf("play the move?: ");
            scanf("%d", &ai_play);
            printf("\n");
            if(ai_play){
                play_move(g, move);
                cli_snake_add(&cli_snake, move);
            }
        }
    } while(!over(g));
    cli_print_game(g, &cli_snake);
    printf("game over, score: %f\n", endgame_evaluation(g));
}

int main(){
    while(1){
        start();
        getchar();
    }
    return 0;
}