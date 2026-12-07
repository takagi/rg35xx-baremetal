#ifndef PIPES_H
#define PIPES_H

/* pipes.sh: a pipe wanders over a 40x15 grid of 8x16 characters drawn twice their size, turning now and then
   and leaving box-drawing lines in its colour; the screen starts over after PIPES_RESET characters. */

#define PIPES_SCALE 2
#define PIPES_COLS (640 / (8 * PIPES_SCALE))
#define PIPES_ROWS (480 / (16 * PIPES_SCALE))

void pipes_start(unsigned int seed);

/* every pipe moves one character */
void pipes_step(void);

/* the whole grid, so whatever was on screen (the menu) is gone */
void pipes_draw(volatile unsigned int *fb, int stride);

#endif
