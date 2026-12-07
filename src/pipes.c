#include "pipes.h"
#include "text.h"

typedef unsigned int uint32_t;

#define NPIPES      1
#define PIPES_RESET 1000   /* characters, about 33 s at 30 a second before the screen starts over */
#define TURN_ODDS   13     /* turn left or right each 1 in 13 steps, like pipes.sh -s 13 */

/* directions, clockwise */
enum { UP, RIGHT, DOWN, LEFT };

/* the code page 437 single-line character for a pipe that was going one way and goes on another; pipes.sh's
   default heavy lines are not in the font */
static const unsigned char glyph[4][4] = {
    /* from UP, RIGHT, DOWN, LEFT to UP, RIGHT, DOWN, LEFT; reversing never happens */
    {0xb3, 0xda, 0, 0xbf}, {0xd9, 0xc4, 0xbf, 0}, {0, 0xc0, 0xb3, 0xd9}, {0xc0, 0, 0xda, 0xc4},
};

/* the pipes' colours, in the order of ANSI colours 1-7 (red, green, yellow, blue, magenta, cyan, white), on black */
static const uint32_t ansi[] = {
    0xffd54e53u, 0xffb9ca4au, 0xffe7c547u, 0xff7aa6dau, 0xffc397d8u, 0xff70c0b1u, 0xffeaeaeau,
};
#define NCOLORS ((int)(sizeof ansi / sizeof ansi[0]))

static unsigned char chars[PIPES_ROWS][PIPES_COLS];
static unsigned char colors[PIPES_ROWS][PIPES_COLS];

static struct {
    int x, y, dir, color;
} pipes[NPIPES];

static uint32_t rng;
static int drawn;

static uint32_t rnd(uint32_t n) {
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng % n;
}

static void clear(void) {
    for (int y = 0; y < PIPES_ROWS; y++)
        for (int x = 0; x < PIPES_COLS; x++) chars[y][x] = ' ';
    drawn = 0;
}

void pipes_start(unsigned int seed) {
    rng = seed ? seed : 0x9E3779B9u;
    clear();
    for (int k = 0; k < NPIPES; k++) {
        pipes[k].x = (int)rnd(PIPES_COLS);
        pipes[k].y = (int)rnd(PIPES_ROWS);
        pipes[k].dir = (int)rnd(4);
        pipes[k].color = (int)rnd(NCOLORS);
    }
}

void pipes_step(void) {
    for (int k = 0; k < NPIPES; k++) {
        int dir = pipes[k].dir;
        uint32_t r = rnd(TURN_ODDS);
        int next = r == 0 ? (dir + 3) % 4 : r == 1 ? (dir + 1) % 4 : dir;
        chars[pipes[k].y][pipes[k].x] = glyph[dir][next];
        colors[pipes[k].y][pipes[k].x] = (unsigned char)pipes[k].color;
        /* move on; going off an edge comes back on the other side in a new colour, as pipes.sh does */
        int x = pipes[k].x + (next == RIGHT) - (next == LEFT);
        int y = pipes[k].y + (next == DOWN) - (next == UP);
        if (x < 0 || x >= PIPES_COLS || y < 0 || y >= PIPES_ROWS) pipes[k].color = (int)rnd(NCOLORS);
        pipes[k].x = (x + PIPES_COLS) % PIPES_COLS;
        pipes[k].y = (y + PIPES_ROWS) % PIPES_ROWS;
        pipes[k].dir = next;
        if (++drawn >= PIPES_RESET) clear();
    }
}

void pipes_draw(volatile unsigned int *fb, int stride) {
    for (int y = 0; y < PIPES_ROWS; y++)
        for (int x = 0; x < PIPES_COLS; x++)
            text_char(fb, stride, x * 8 * PIPES_SCALE, y * 16 * PIPES_SCALE, chars[y][x], ansi[colors[y][x]],
                      0xff000000u, PIPES_SCALE, 0);
}
