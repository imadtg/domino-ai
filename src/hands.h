#ifndef HANDS_H
#define HANDS_H
#include <stdint.h>
#include "cst.h"

#define ALL_TILES_MASK 0x0FFFFFFFu

// Canonical bitboard tables for double-6 dominoes (tile id 0..27).
extern const uint8_t TILE_ID[PIPS][PIPS];
extern const uint32_t TILE_BIT[PIPS][PIPS];
extern const uint8_t TILE_HI[DCOUNT];
extern const uint8_t TILE_LO[DCOUNT];
extern const uint8_t TILE_WEIGHT[DCOUNT];
extern const uint32_t PIP_MASK[PIPS];
extern const uint16_t PW_LUT[4][128];

typedef struct {
    uint32_t poss[NP + 1];      // bit id set iff tile id can be in owner's hand
    uint8_t hand_sizes[NP + 1];
} Hands;

static inline int popcnt28(uint32_t x){
#if defined(__POPCNT__) || defined(__wasm__) || defined(__aarch64__)
    return __builtin_popcount(x);
#else
    x -= (x >> 1) & 0x55555555u;
    x = (x & 0x33333333u) + ((x >> 2) & 0x33333333u);
    x = (x + (x >> 4)) & 0x0F0F0F0Fu;
    return (int)((x * 0x01010101u) >> 24);
#endif
}

// Bitmask of tiles with >= 2 possible owners (liquid tiles).
static inline uint32_t hands_multi(Hands *hands){
    uint32_t seen = 0, multi = 0;
    for(int p = 0; p <= NP; p++){
        multi |= seen & hands->poss[p];
        seen |= hands->poss[p];
    }
    return multi;
}

// Returns packed (popcount << 8) | pip_weight for a 28-bit tile mask.
static inline uint32_t mask_pw(uint32_t m){
    return (uint32_t)PW_LUT[0][m & 0x7Fu]
         + (uint32_t)PW_LUT[1][(m >> 7) & 0x7Fu]
         + (uint32_t)PW_LUT[2][(m >> 14) & 0x7Fu]
         + (uint32_t)PW_LUT[3][m >> 21];
}

// Ownership queries
static inline int possible_possession(int player, Hands *hands, int i, int j){
    return (hands->poss[player] & TILE_BIT[i][j]) != 0;
}

static inline int sole_possession(int player, Hands *hands, int i, int j){
    uint32_t bit = TILE_BIT[i][j];
    return (hands->poss[player] & bit) != 0 && (hands_multi(hands) & bit) == 0;
}

static inline int certain(Hands *hands, int i, int j){
    return (hands_multi(hands) & TILE_BIT[i][j]) == 0;
}

// Hand testing
static inline int hand_is_solid(int player, Hands *hands){
    return (hands->poss[player] & hands_multi(hands)) == 0;
}

static inline int hand_is_empty(int player, Hands *hands){
    return hands->hand_sizes[player] == 0;
}

static inline int boneyard_is_pickable(Hands *hands){
#if BLOCK
    return 0;
#else
    return !hand_is_empty(BONEYARD, hands);
#endif
}

// Ownership modifications after moves/start
void collapse_piece(int player, Hands *hands, int i, int j);
void absent_piece(int player, Hands *hands, int i, int j);
void emit_collapse(Hands *hands);

// Weight queries
static inline float weight_with_multi(Hands *hands, int player, uint32_t multi){
    uint32_t p = hands->poss[player];
    uint32_t solid = p & ~multi;
    uint32_t liquid = p & multi;
    int sw = 0, ssz = 0;
    if(solid){
        uint32_t spw = mask_pw(solid);
        sw = (int)(spw & 0xFFu);
        ssz = (int)(spw >> 8);
    }
    if(!liquid)
        return (float)sw;
    uint32_t lpw = mask_pw(liquid);
    int lw = (int)(lpw & 0xFFu);
    int lsz = (int)(lpw >> 8);
    return (float)(lw * ((int)hands->hand_sizes[player] - ssz)) / (float)lsz + (float)sw;
}

static inline float weight(Hands *hands, int player){
    return weight_with_multi(hands, player, hands_multi(hands));
}

// Hand print
void print_hand(Hands *hands, int player);
void print_hands(Hands *hands);

// Hand initialization
void get_hand_sizes(Hands *hands);
void init_hands(Hands *hands);
void get_hand(Hands *hands, int player);

#endif
