#ifndef LIFE_GAME_H
#define LIFE_GAME_H

/* Conway's Game of Life on a 160x120 torus, each cell 4x4 pixels. LIFE_W x LIFE_H may be any whole-number
   division of LIFE_OUT_W x LIFE_OUT_H. */

#define LIFE_W 160
#define LIFE_H 120
#define LIFE_OUT_W 640
#define LIFE_OUT_H 480
#define LIFE_MAX_PARTS 4

/* a fresh random field, about a quarter alive */
void life_seed(unsigned int seed);

/* the next generation for this part's band of rows; parts may run at the same time on different cores */
void life_step_rows(int part, int nparts);

/* after every part has stepped: make the next generation current. Returns 1 if the field has settled into
   still lifes and blinkers for a while, so the caller can seed it again. */
int life_finish(void);

unsigned int life_generation(void);
unsigned int life_population(void);

/* writes LIFE_OUT_W pixels of output row y as 0xFFRRGGBB */
void life_render_row(int y, unsigned int *out);

#endif
