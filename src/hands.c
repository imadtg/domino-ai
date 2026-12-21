#include "hands.h"

uint32_t TILE_BIT[PIPS][PIPS];
uint8_t TILE_HI[DCOUNT];
uint8_t TILE_LO[DCOUNT];
uint8_t TILE_WEIGHT[DCOUNT];
uint32_t PIP_MASK[PIPS];
// Pip weight sum for each WEIGHT_BITS-wide tile chunk.
uint8_t WEIGHT_LUT[WEIGHT_CHUNKS][WEIGHT_LUT_SIZE];

static __attribute__((constructor))
void init_hands_tables(){
    int id = 0;
    for(int i = 0; i < PIPS; i++){
        PIP_MASK[i] = 0;
    }
    for(int i = 0; i < PIPS; i++){
        for(int j = 0; j <= i; j++){
            uint32_t bit = 1u << id;
            TILE_BIT[i][j] = TILE_BIT[j][i] = bit;
            TILE_HI[id] = i;
            TILE_LO[id] = j;
            TILE_WEIGHT[id] = i + j;
            PIP_MASK[i] |= bit;
            PIP_MASK[j] |= bit;
            id++;
        }
    }
    for(int chunk = 0; chunk < WEIGHT_CHUNKS; chunk++){
        WEIGHT_LUT[chunk][0] = 0;
        for(int m = 1; m < WEIGHT_LUT_SIZE; m++){
            int b = __builtin_ctz(m);
            int tile = chunk * WEIGHT_BITS + b;
            WEIGHT_LUT[chunk][m] = WEIGHT_LUT[chunk][m & (m - 1)]
                                 + (tile < DCOUNT ? TILE_WEIGHT[tile] : 0);
        }
    }
}

KEEPALIVE
void collapse_piece(int player, Hands *hands, int i, int j){ // collapse piece to the player
    uint32_t bit = TILE_BIT[i][j];
    uint32_t multi = hands_multi(hands);
    if(!(multi & bit) || !(hands->poss[player] & bit))
        return;
    clear_tile_bit(hands, bit);
    hands->poss[player] |= bit;
}

KEEPALIVE
void absent_piece(int player, Hands *hands, int i, int j){ // piece is not in the player's hand
    uint32_t bit = TILE_BIT[i][j];
    uint32_t multi = hands_multi(hands);
    if(!(hands->poss[player] & bit) || !(multi & bit))
        return;
    hands->poss[player] &= ~bit;
}

KEEPALIVE
void emit_collapse(Hands *hands){
    while(1){
        uint32_t multi = hands_multi(hands);
        if(!multi)
            return;
        int multi_cnt = -1;
        int changed = 0;
        for(int p = 0; p <= NP; p++){
            uint32_t liq = liquid_mask(p, hands, multi);
            if(!liq)
                continue;
            uint32_t sol = solid_mask(p, hands, multi);
            int ssz = sol ? __builtin_popcount(sol) : 0;
            int need = hands->hand_sizes[p] - ssz;
            if(need == 0){
                hands->poss[p] = sol;
                changed = 1;
                break;
            }
            int lsz;
            if(liq == multi){
                if(multi_cnt < 0)
                    multi_cnt = __builtin_popcount(multi);
                lsz = multi_cnt;
            } else {
                lsz = __builtin_popcount(liq);
            }
            if(need == lsz){
                uint32_t keep = ~liq;
                for(int q = 0; q <= NP; q++){
                    if(q != p)
                        hands->poss[q] &= keep;
                }
                changed = 1;
                break;
            }
        }
        if(!changed)
            return;
    }
}

void print_hand(Hands *hands, int player) {
    if (player == BONEYARD) printf("Boneyard:");
    else printf("Player %d:", player);
    uint32_t multi = hands_multi(hands);
    uint32_t pm = hands->poss[player];
    for (int i = 0; i < PIPS; i++) {
        for (int j = 0; j <= i; j++) {
            uint32_t bit = TILE_BIT[i][j];
            if (pm & bit) {
                printf(" [%d|%d]", i, j);
                if (!(multi & bit))
                    printf("*");
            }
        }
    }
    uint32_t sol = solid_mask(player, hands, multi);
    uint32_t liq = liquid_mask(player, hands, multi);
    int ssz = __builtin_popcount(sol), sw = mask_weight(sol);
    int lsz = __builtin_popcount(liq), lw_sum = mask_weight(liq);
    float lw = lsz ? (float)(lw_sum * (hands->hand_sizes[player] - ssz)) / (float)lsz : 0.0f;
    printf("\nsizes: liquid = %d, solid = %d, true = %d, weights: %d + %f = %f\n",
           lsz, ssz, hands->hand_sizes[player], sw, lw, sw + lw);
}

void print_hands(Hands *hands){
    for(int i = 0; i <= NP; i++) {
        print_hand(hands, i);
    }
}

void get_hand_sizes(Hands *hands) {
    // TODO: allow silent games
    int sz;
    for(int i = 0; i < NP; i++){
        printf("Player %d: ", i);
        scanf("%d", &sz);
        hands->hand_sizes[i] = (uint8_t)sz;
    }
    printf("Boneyard: ");
    scanf("%d", &sz);
    hands->hand_sizes[BONEYARD] = (uint8_t)sz;
}

// initialize a hands struct
void init_hands(Hands *hands){
    for(int p = 0; p <= NP; p++){
        hands->poss[p] = ALL_TILES_MASK;
        hands->hand_sizes[p] = 0;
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
