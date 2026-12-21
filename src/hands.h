#ifndef HANDS_H
#define HANDS_H
#include <stdint.h>
#include "cst.h"

#define ALL_TILES_MASK ((1u << DCOUNT) - 1)
#define WEIGHT_BITS 7
#define WEIGHT_CHUNKS ((DCOUNT + WEIGHT_BITS - 1) / WEIGHT_BITS)
#define WEIGHT_LUT_SIZE (1 << WEIGHT_BITS)
#define WEIGHT_MASK ((1u << WEIGHT_BITS) - 1)

// Canonical bitboard tables (populated at startup).
extern uint32_t TILE_BIT[PIPS][PIPS];
extern uint8_t TILE_HI[DCOUNT];
extern uint8_t TILE_LO[DCOUNT];
extern uint8_t TILE_WEIGHT[DCOUNT];
extern uint32_t PIP_MASK[PIPS];
extern uint8_t WEIGHT_LUT[WEIGHT_CHUNKS][WEIGHT_LUT_SIZE];

typedef struct {
    uint32_t poss[NP + 1];      // bit id set iff tile id can be in owner's hand
    uint8_t hand_sizes[NP + 1];
} Hands;

// Bitmask of tiles with >= 2 possible owners (liquid tiles).
static inline uint32_t hands_multi(Hands *hands){
    uint32_t seen = 0, multi = 0;
    for(int p = 0; p <= NP; p++){
        multi |= seen & hands->poss[p];
        seen |= hands->poss[p];
    }
    return multi;
}

static inline uint32_t solid_mask(int player, Hands *hands, uint32_t multi){
    return hands->poss[player] & ~multi;
}

static inline uint32_t liquid_mask(int player, Hands *hands, uint32_t multi){
    return hands->poss[player] & multi;
}

static inline int solid_size(int player, Hands *hands){
    return __builtin_popcount(solid_mask(player, hands, hands_multi(hands)));
}

static inline int liquid_size(int player, Hands *hands){
    return __builtin_popcount(liquid_mask(player, hands, hands_multi(hands)));
}

static inline void clear_tile_bit(Hands *hands, uint32_t bit){
    uint32_t keep = ~bit;
    for(int p = 0; p <= NP; p++){
        hands->poss[p] &= keep;
    }
}

// Total pip weight of all tiles set in a tile mask.
static inline int mask_weight(uint32_t m){
    int w = 0;
    for(int c = 0; c < WEIGHT_CHUNKS; c++){
        w += WEIGHT_LUT[c][(m >> (c * WEIGHT_BITS)) & WEIGHT_MASK];
    }
    return w;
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
    uint32_t solid = solid_mask(player, hands, multi);
    uint32_t liquid = liquid_mask(player, hands, multi);
    int sw = solid ? mask_weight(solid) : 0;
    if(!liquid)
        return (float)sw;
    int ssz = solid ? __builtin_popcount(solid) : 0;
    int lw = mask_weight(liquid);
    int lsz = __builtin_popcount(liquid);
    return (float)(lw * (hands->hand_sizes[player] - ssz)) / (float)lsz + (float)sw;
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
