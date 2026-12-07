/* Game of Life (life.c) as an app: a generation every LIFE_FRAMES frames, 10 a second, slow enough to follow;
   the frames in between only keep the buttons answered. Start, or a field that has settled, seeds a new one. */
#include "core.h"
#include "life.h"

#define LIFE_FRAMES 3
static int wait;

static void step_job(int part, int nparts) {
    life_step_rows(part, nparts);
}

static void row(int y, unsigned int *out, int part) {
    (void)part;
    life_render_row(y, out);
}

static void start(const struct core *c, unsigned int seed) {
    (void)c;
    life_seed(seed);
    wait = 0;
}

static void frame(const struct core *c, unsigned int held, unsigned int pressed, unsigned long deadline) {
    (void)held;
    (void)deadline;
    if (pressed & BTN_START) life_seed((unsigned int)c->ticks());
    if (++wait >= LIFE_FRAMES) {
        wait = 0;
        c->run_parallel(step_job);
        if (life_finish()) life_seed((unsigned int)c->ticks());
    }
    c->draw_rows(row);
}

static void report(const struct core *c) {
    c->print("  generation ");
    c->print_dec(life_generation());
    c->print(", population ");
    c->print_dec(life_population());
    c->print("\r\n");
}

const struct app app_life = {
    .name = "Game of Life",
    .frame_hz = 30,
    .start = start,
    .frame = frame,
    .report = report,
};

APP_HEADER(app_life)
