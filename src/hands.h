#ifndef HANDS_H
#define HANDS_H
#include <stdint.h>
#include "cst.h"

#define ALL_TILES_MASK ((1u << DCOUNT) - 1)
#define WEIGHT_BITS 7
#define WEIGHT_CHUNKS ((DCOUNT + WEIGHT_BITS - 1) / WEIGHT_BITS)
#define WEIGHT_TABLE_SIZE (1 << WEIGHT_BITS)
#define WEIGHT_MASK ((1u << WEIGHT_BITS) - 1)

// Canonical bitboard tables (populated at startup).
extern uint32_t TILE_BIT[PIPS][PIPS];
extern uint8_t TILE_HIGH[DCOUNT];
extern uint8_t TILE_LOW[DCOUNT];
extern uint8_t TILE_WEIGHT[DCOUNT];
extern uint32_t PIP_MASK[PIPS];
extern uint8_t WEIGHT_TABLE[WEIGHT_CHUNKS][WEIGHT_TABLE_SIZE];

typedef struct {
    uint32_t possible[NP + 1];  // bit tile_id set iff tile can be in owner's hand
    uint8_t hand_sizes[NP + 1];
} Hands;

// Bitmask of tiles with >= 2 possible owners (liquid tiles).
static inline uint32_t all_liquid_tiles(Hands *hands){
    uint32_t seen = 0, liquid = 0;
    for(int player = 0; player <= NP; player++){
        liquid |= seen & hands->possible[player];
        seen |= hands->possible[player];
    }
    return liquid;
}

static inline uint32_t solid_mask(int player, Hands *hands, uint32_t all_liquid){
    return hands->possible[player] & ~all_liquid;
}

static inline uint32_t liquid_mask(int player, Hands *hands, uint32_t all_liquid){
    return hands->possible[player] & all_liquid;
}

static inline int solid_size(int player, Hands *hands){
    return __builtin_popcount(solid_mask(player, hands, all_liquid_tiles(hands)));
}

static inline int liquid_size(int player, Hands *hands){
    return __builtin_popcount(liquid_mask(player, hands, all_liquid_tiles(hands)));
}

static inline void clear_tile_bit(Hands *hands, uint32_t bit){
    uint32_t keep = ~bit;
    for(int player = 0; player <= NP; player++){
        hands->possible[player] &= keep;
    }
}

// Total pip weight of all tiles set in a tile mask.
static inline int mask_weight(uint32_t mask){
    int total_weight = 0;
    for(int chunk = 0; chunk < WEIGHT_CHUNKS; chunk++){
        total_weight += WEIGHT_TABLE[chunk][(mask >> (chunk * WEIGHT_BITS)) & WEIGHT_MASK];
    }
    return total_weight;
}

// Ownership queries
static inline int possible_possession(int player, Hands *hands, int i, int j){
    return (hands->possible[player] & TILE_BIT[i][j]) != 0;
}

static inline int sole_possession(int player, Hands *hands, int i, int j){
    uint32_t bit = TILE_BIT[i][j];
    return (hands->possible[player] & bit) != 0 && (all_liquid_tiles(hands) & bit) == 0;
}

static inline int certain(Hands *hands, int i, int j){
    return (all_liquid_tiles(hands) & TILE_BIT[i][j]) == 0;
}

// Hand testing
static inline int hand_is_solid(int player, Hands *hands){
    return (hands->possible[player] & all_liquid_tiles(hands)) == 0;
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
static inline float weight_with_liquid(Hands *hands, int player, uint32_t all_liquid){
    uint32_t solid = solid_mask(player, hands, all_liquid);
    uint32_t liquid = liquid_mask(player, hands, all_liquid);
    int solid_weight = solid ? mask_weight(solid) : 0;
    if(!liquid)
        return (float)solid_weight;
    int solid_count = solid ? __builtin_popcount(solid) : 0;
    int liquid_weight = mask_weight(liquid);
    int liquid_count = __builtin_popcount(liquid);
    return (float)(liquid_weight * (hands->hand_sizes[player] - solid_count)) / (float)liquid_count
         + (float)solid_weight;
}

static inline float weight(Hands *hands, int player){
    return weight_with_liquid(hands, player, all_liquid_tiles(hands));
}

// Hand print
void print_hand(Hands *hands, int player);
void print_hands(Hands *hands);

// Hand initialization
void get_hand_sizes(Hands *hands);
void init_hands(Hands *hands);
void get_hand(Hands *hands, int player);

#endif
