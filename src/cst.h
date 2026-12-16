#ifndef CST_H
#define CST_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <float.h>

#define BLOCK 0 // block picking from the boneyard, like in the blocking game.
#define PIPS 7 // the number of possible pip numbers, counts from 0 to PIPS-1.
#define MAX_NUM_PLY_MOVE (PIPS*2+1) // max number of possible moves assuming snake is nonempty
#define NP 2 // the number of players, it is 2 for now.
#define BONEYARD NP // index of the boneyard in hands arrays and ownership masks
#define SELF 1 // the player from whose perspective the game is tracked
#define DCOUNT ((PIPS*(PIPS+1))/2) // total number of distinct dominoes
#define LGCOUNT (DCOUNT/2+1) // this is embarassing

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#define KEEPALIVE EMSCRIPTEN_KEEPALIVE
#else
#define KEEPALIVE
#endif

#endif