/* pipes.sh (pipes.c) as an app: one character a frame, 30 a second, slower than pipes.sh to watch it unhurried.
   Start begins again on a clear screen. */
#include "core.h"
#include "pipes.h"

static void start(const struct core *c, unsigned int seed) {
    (void)c;
    pipes_start(seed);
}

static void frame(const struct core *c, unsigned int held, unsigned int pressed, unsigned long deadline) {
    (void)held;
    (void)deadline;
    if (pressed & BTN_START) pipes_start((unsigned int)c->ticks());
    pipes_step();
    pipes_draw(c->fb, c->width);
}

const struct app app_pipes = {
    .name = "Pipes",
    .frame_hz = 30,
    .start = start,
    .frame = frame,
};

APP_HEADER(app_pipes)
