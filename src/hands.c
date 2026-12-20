#include "hands.h"

uint32_t TILE_BIT[PIPS][PIPS];
uint8_t TILE_HI[DCOUNT];
uint8_t TILE_LO[DCOUNT];
uint8_t TILE_WEIGHT[DCOUNT];
uint32_t PIP_MASK[PIPS];
// Packed (popcount << 8) | pip_weight for each 7-bit tile chunk (max total weight 168 < 256).
uint16_t PW_LUT[4][128];

KEEPALIVE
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
    for(int chunk = 0; chunk < 4; chunk++){
        PW_LUT[chunk][0] = 0;
        for(int m = 1; m < 128; m++){
            int b = __builtin_ctz(m);
            PW_LUT[chunk][m] = PW_LUT[chunk][m & (m - 1)]
                             + ((1 << 8) | TILE_WEIGHT[chunk * 7 + b]);
        }
    }
}

KEEPALIVE
void collapse_piece(int player, Hands *hands, int i, int j){ // collapse piece to the player
    uint32_t bit = TILE_BIT[i][j];
    uint32_t multi = hands_multi(hands);
    if(!(multi & bit) || !(hands->poss[player] & bit))
        return;
    uint32_t keep = ~bit;
    for(int p = 0; p <= NP; p++){
        hands->poss[p] &= keep;
    }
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
    for(;;){
        uint32_t multi = hands_multi(hands);
        if(!multi)
            return;
        int multi_cnt = -1;
        int changed = 0;
        for(int p = 0; p <= NP; p++){
            uint32_t pm = hands->poss[p];
            uint32_t liq = pm & multi;
            if(!liq)
                continue;
            uint32_t sol = pm & ~multi;
            int ssz = sol ? popcnt28(sol) : 0;
            int need = hands->hand_sizes[p] - ssz;
            if(need == 0){
                hands->poss[p] = sol;
                changed = 1;
                break;
            }
            int lsz;
            if(liq == multi){
                if(multi_cnt < 0)
                    multi_cnt = popcnt28(multi);
                lsz = multi_cnt;
            } else {
                lsz = popcnt28(liq);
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
    uint32_t sol = pm & ~multi;
    uint32_t liq = pm & multi;
    int spw = mask_pw(sol);
    int lpw = mask_pw(liq);
    int ssz = spw >> 8, sw = spw & 0xFF;
    int lsz = lpw >> 8, lw_sum = lpw & 0xFF;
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
