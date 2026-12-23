#include "hands.h"

uint32_t TILE_BIT[PIPS][PIPS];
uint8_t TILE_HIGH[DCOUNT];
uint8_t TILE_LOW[DCOUNT];
uint8_t TILE_WEIGHT[DCOUNT];
uint32_t PIP_MASK[PIPS];
// Pip weight sum for each WEIGHT_BITS-wide tile chunk.
uint8_t WEIGHT_TABLE[WEIGHT_CHUNKS][WEIGHT_TABLE_SIZE];

static __attribute__((constructor))
void init_hands_tables(){
    int tile_id = 0;
    for(int i = 0; i < PIPS; i++){
        PIP_MASK[i] = 0;
    }
    for(int i = 0; i < PIPS; i++){
        for(int j = 0; j <= i; j++){
            uint32_t bit = 1u << tile_id;
            TILE_BIT[i][j] = TILE_BIT[j][i] = bit;
            TILE_HIGH[tile_id] = i;
            TILE_LOW[tile_id] = j;
            TILE_WEIGHT[tile_id] = i + j;
            PIP_MASK[i] |= bit;
            PIP_MASK[j] |= bit;
            tile_id++;
        }
    }
    for(int chunk = 0; chunk < WEIGHT_CHUNKS; chunk++){
        WEIGHT_TABLE[chunk][0] = 0;
        for(int mask = 1; mask < WEIGHT_TABLE_SIZE; mask++){
            int bit_index = __builtin_ctz(mask);
            int tile = chunk * WEIGHT_BITS + bit_index;
            WEIGHT_TABLE[chunk][mask] = WEIGHT_TABLE[chunk][mask & (mask - 1)]
                                      + (tile < DCOUNT ? TILE_WEIGHT[tile] : 0);
        }
    }
}

// Bitmask of tiles with >= 2 possible owners (liquid tiles).
uint32_t all_liquid_tiles(Hands *hands){
    uint32_t seen = 0, liquid = 0;
    for(int player = 0; player <= NP; player++){
        liquid |= seen & hands->possible[player];
        seen |= hands->possible[player];
    }
    return liquid;
}

uint32_t solid_mask(int player, Hands *hands){
    return hands->possible[player] & ~all_liquid_tiles(hands);
}

uint32_t liquid_mask(int player, Hands *hands){
    return hands->possible[player] & all_liquid_tiles(hands);
}

int solid_size(int player, Hands *hands){
    return __builtin_popcount(solid_mask(player, hands));
}

int liquid_size(int player, Hands *hands){
    return __builtin_popcount(liquid_mask(player, hands));
}

void clear_tile_bit(Hands *hands, uint32_t bit){
    uint32_t keep = ~bit;
    for(int player = 0; player <= NP; player++){
        hands->possible[player] &= keep;
    }
}

// Total pip weight of all tiles set in a tile mask.
int mask_weight(uint32_t mask){
    int total_weight = 0;
    for(int chunk = 0; chunk < WEIGHT_CHUNKS; chunk++){
        total_weight += WEIGHT_TABLE[chunk][(mask >> (chunk * WEIGHT_BITS)) & WEIGHT_MASK];
    }
    return total_weight;
}

int possible_possession(int player, Hands *hands, int i, int j){
    return (hands->possible[player] & TILE_BIT[i][j]) != 0;
}

int sole_possession(int player, Hands *hands, int i, int j){
    uint32_t bit = TILE_BIT[i][j];
    return (hands->possible[player] & bit) != 0 && (all_liquid_tiles(hands) & bit) == 0;
}

int certain(Hands *hands, int i, int j){
    return (all_liquid_tiles(hands) & TILE_BIT[i][j]) == 0;
}

int hand_is_solid(int player, Hands *hands){
    return (hands->possible[player] & all_liquid_tiles(hands)) == 0;
}

int hand_is_empty(int player, Hands *hands){
    return hands->hand_sizes[player] == 0;
}

int boneyard_is_pickable(Hands *hands){
#if BLOCK
    return 0;
#else
    return !hand_is_empty(BONEYARD, hands);
#endif
}

float weight(Hands *hands, int player){
    uint32_t solid = solid_mask(player, hands);
    uint32_t liquid = liquid_mask(player, hands);
    int solid_weight = solid ? mask_weight(solid) : 0;
    if(!liquid)
        return (float)solid_weight;
    int solid_count = __builtin_popcount(solid);
    int liquid_weight = mask_weight(liquid);
    int liquid_count = __builtin_popcount(liquid);
    return (float)(liquid_weight * (hands->hand_sizes[player] - solid_count)) / (float)liquid_count
         + (float)solid_weight;
}

KEEPALIVE
void collapse_piece(int player, Hands *hands, int i, int j){ // collapse piece to the player
    uint32_t bit = TILE_BIT[i][j];
    if(!(all_liquid_tiles(hands) & bit) || !(hands->possible[player] & bit))
        return;
    clear_tile_bit(hands, bit);
    hands->possible[player] |= bit;
}

KEEPALIVE
void absent_piece(int player, Hands *hands, int i, int j){ // piece is not in the player's hand
    uint32_t bit = TILE_BIT[i][j];
    if(!(hands->possible[player] & bit) || !(all_liquid_tiles(hands) & bit))
        return;
    hands->possible[player] &= ~bit;
}

KEEPALIVE
void emit_collapse(Hands *hands){
    int changed;
    do {
        changed = 0;
        for(int player = 0; player <= NP; player++){
            uint32_t liquid = liquid_mask(player, hands);
            if(!liquid)
                continue;
            uint32_t solid = solid_mask(player, hands);
            int needed = hands->hand_sizes[player] - __builtin_popcount(solid);
            if(needed == 0){
                hands->possible[player] = solid;
                changed = 1;
                break;
            }
            if(needed == __builtin_popcount(liquid)){
                uint32_t keep = ~liquid;
                for(int other = 0; other <= NP; other++){
                    if(other != player)
                        hands->possible[other] &= keep;
                }
                changed = 1;
                break;
            }
        }
    } while(changed);
}

void print_hand(Hands *hands, int player) {
    if (player == BONEYARD) printf("Boneyard:");
    else printf("Player %d:", player);
    uint32_t all_liquid = all_liquid_tiles(hands);
    uint32_t possible = hands->possible[player];
    for (int i = 0; i < PIPS; i++) {
        for (int j = 0; j <= i; j++) {
            uint32_t bit = TILE_BIT[i][j];
            if (possible & bit) {
                printf(" [%d|%d]", i, j);
                if (!(all_liquid & bit))
                    printf("*");
            }
        }
    }
    uint32_t solid = solid_mask(player, hands);
    uint32_t liquid = liquid_mask(player, hands);
    int solid_count = __builtin_popcount(solid), solid_weight = mask_weight(solid);
    int liquid_count = __builtin_popcount(liquid), liquid_weight_sum = mask_weight(liquid);
    float liquid_weight = liquid_count
        ? (float)(liquid_weight_sum * (hands->hand_sizes[player] - solid_count)) / (float)liquid_count
        : 0.0f;
    printf("\nsizes: liquid = %d, solid = %d, true = %d, weights: %d + %f = %f\n",
           liquid_count, solid_count, hands->hand_sizes[player], solid_weight, liquid_weight, solid_weight + liquid_weight);
}

void print_hands(Hands *hands){
    for(int i = 0; i <= NP; i++) {
        print_hand(hands, i);
    }
}

void get_hand_sizes(Hands *hands) {
    // TODO: allow silent games
    int size;
    for(int i = 0; i < NP; i++){
        printf("Player %d: ", i);
        scanf("%d", &size);
        hands->hand_sizes[i] = (uint8_t)size;
    }
    printf("Boneyard: ");
    scanf("%d", &size);
    hands->hand_sizes[BONEYARD] = (uint8_t)size;
}

// initialize a hands struct
void init_hands(Hands *hands){
    for(int player = 0; player <= NP; player++){
        hands->possible[player] = ALL_TILES_MASK;
        hands->hand_sizes[player] = 0;
    }
}

void get_hand(Hands *hands, int player) {
    int left, right;
    uint32_t mask = 0;
    if (player == BONEYARD) printf("Give boneyard: \n");
    else printf("Give player %d's dominoes: \n", player);
    for (int i = 0; i < hands->hand_sizes[player]; i++) {
        printf("Give domino %d: ", i);
        do {
            scanf("%d %d", &left, &right);
        } while (left < 0 || left >= PIPS || right < 0 || right >= PIPS || (mask & TILE_BIT[left][right]));
        mask |= TILE_BIT[left][right];
    }
    for (int i = 0; i < PIPS; i++) {
        for (int j = 0; j <= i; j++) {
            if (mask & TILE_BIT[i][j])
                collapse_piece(player, hands, i, j);
            else
                absent_piece(player, hands, i, j);
        }
    }
    emit_collapse(hands);
}
