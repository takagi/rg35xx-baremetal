#include "life.h"

typedef unsigned char uint8_t;
typedef unsigned int uint32_t;

/* two generations, swapped each step; a cell is 1 alive, 0 dead */
static uint8_t cells[2][LIFE_H][LIFE_W];
static int cur;

static uint32_t generation;
static uint32_t pop_part[LIFE_MAX_PARTS];
/* population of the last few generations, to notice when nothing changes any more */
static uint32_t pop_hist[2], quiet;
#define QUIET_GENERATIONS 90

#define ALIVE 0xffe8fff4u
#define DEAD  0xff000000u

void life_seed(unsigned int seed) {
    uint32_t s = seed ? seed : 0x9E3779B9u;
    cur = 0;
    for (int y = 0; y < LIFE_H; y++)
        for (int x = 0; x < LIFE_W; x++) {
            s ^= s << 13;
            s ^= s >> 17;
            s ^= s << 5;
            cells[0][y][x] = (s >> 24) < 64;
        }
    generation = 0;
    pop_hist[0] = pop_hist[1] = quiet = 0;
}

void life_step_rows(int part, int nparts) {
    const uint8_t (*c)[LIFE_W] = cells[cur];
    uint8_t (*n)[LIFE_W] = cells[cur ^ 1];
    uint32_t pop = 0;
    for (int y = LIFE_H * part / nparts; y < LIFE_H * (part + 1) / nparts; y++) {
        const uint8_t *up = c[(y + LIFE_H - 1) % LIFE_H], *mid = c[y], *dn = c[(y + 1) % LIFE_H];
        for (int x = 0; x < LIFE_W; x++) {
            int l = (x + LIFE_W - 1) % LIFE_W, r = (x + 1) % LIFE_W;
            int k = up[l] + up[x] + up[r] + mid[l] + mid[r] + dn[l] + dn[x] + dn[r];
            uint8_t alive = k == 3 || (k == 2 && mid[x]);
            n[y][x] = alive;
            pop += alive;
        }
    }
    pop_part[part] = pop;
}

int life_finish(void) {
    cur ^= 1;
    generation++;
    uint32_t pop = life_population();
    /* still lifes repeat every generation and blinkers every second one */
    quiet = (pop == pop_hist[1]) ? quiet + 1 : 0;
    pop_hist[1] = pop_hist[0];
    pop_hist[0] = pop;
    return quiet >= QUIET_GENERATIONS;
}

unsigned int life_generation(void) { return generation; }

unsigned int life_population(void) {
    uint32_t pop = 0;
    for (int k = 0; k < LIFE_MAX_PARTS; k++) pop += pop_part[k];
    return pop;
}

#define LIFE_SCALE (LIFE_OUT_W / LIFE_W)

void life_render_row(int y, unsigned int *out) {
    const uint8_t *row = cells[cur][y / LIFE_SCALE];
    for (int x = 0; x < LIFE_W; x++) {
        uint32_t c = row[x] ? ALIVE : DEAD;
        for (int s = 0; s < LIFE_SCALE; s++) out[LIFE_SCALE * x + s] = c;
    }
}
