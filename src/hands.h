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

// Bitboard helpers
uint32_t all_liquid_tiles(Hands *hands);
uint32_t solid_mask(int player, Hands *hands);
uint32_t liquid_mask(int player, Hands *hands);
int solid_size(int player, Hands *hands);
int liquid_size(int player, Hands *hands);
void clear_tile_bit(Hands *hands, uint32_t bit);
int mask_weight(uint32_t mask);

// Ownership queries
int possible_possession(int player, Hands *hands, int i, int j);
int sole_possession(int player, Hands *hands, int i, int j);
int certain(Hands *hands, int i, int j);

// Hand testing
int hand_is_solid(int player, Hands *hands);
int hand_is_empty(int player, Hands *hands);
int boneyard_is_pickable(Hands *hands);

// Ownership modifications after moves/start
void collapse_piece(int player, Hands *hands, int i, int j);
void absent_piece(int player, Hands *hands, int i, int j);
void emit_collapse(Hands *hands);

// Weight queries
float weight(Hands *hands, int player);

// Hand print
void print_hand(Hands *hands, int player);
void print_hands(Hands *hands);

// Hand initialization
void get_hand_sizes(Hands *hands);
void init_hands(Hands *hands);
void get_hand(Hands *hands, int player);

#endif
