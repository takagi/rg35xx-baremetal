/* Stable Fluids (fluid_sim.c) as an app: runs flat out, Start clears the smoke. Its report breaks the frame down
   into the simulation's phases and the drawing. */
#include "core.h"
#include "fluid_sim.h"

static const struct core *core;

/* fluid_sim.c asks its platform for these two */
unsigned long fluid_ticks(void) { return core->ticks(); }
void fluid_run_parallel(void (*job)(int part, int nparts)) { core->run_parallel(job); }

/* time spent since the last report, and in how many frames */
static unsigned long t_sim, t_render;
static unsigned int frames;

static void start(const struct core *c, unsigned int seed) {
    (void)seed;
    core = c;
    fluid_init();
#ifdef START_STYLE
    /* start as if A had been pressed START_STYLE times, to measure a style without touching the device */
    for (int k = 0; k < START_STYLE; k++) fluid_next_style();
#endif
    t_sim = t_render = 0;
    frames = 0;
    for (int k = 0; k < NPHASES; k++) fluid_phase_ticks[k] = 0;
}

static void frame(const struct core *c, unsigned int held, unsigned int pressed, unsigned long deadline) {
    (void)deadline;
    /* A switching the colour style is off for now; build with -DA_CHANGES_STYLE to bring it back */
#ifdef A_CHANGES_STYLE
    if (pressed & BTN_A) fluid_next_style();
#else
    (void)pressed;
#endif
    if (held & BTN_START) fluid_clear_density();
    unsigned long a = c->ticks();
    fluid_step();
    unsigned long b = c->ticks();
    c->draw_rows(fluid_render_row);
    t_sim += b - a;
    t_render += c->ticks() - b;
    frames++;
}

/* "    label: 1.23 ms/frame" */
static void print_ms(const struct core *c, const char *label, unsigned long dt) {
    unsigned long us = dt * 1000000UL / c->timer_freq / frames;
    c->print(label);
    c->print(": ");
    c->print_dec(us / 1000);
    c->print(".");
    c->print_dec((us % 1000) / 100);
    c->print_dec((us % 100) / 10);
    c->print(" ms/frame\r\n");
}

static void report(const struct core *c) {
    if (!frames) return;
    static const char *const phase_labels[NPHASES] = {
        "    source", "    vorticity", "    pressure", "    advect vel", "    dens",
    };
    print_ms(c, "  sim", t_sim);
    unsigned long phases = 0;
    for (int k = 0; k < NPHASES; k++) {
        print_ms(c, phase_labels[k], fluid_phase_ticks[k]);
        phases += fluid_phase_ticks[k];
        fluid_phase_ticks[k] = 0;
    }
    print_ms(c, "    other", t_sim - phases);
    print_ms(c, "  render", t_render);
#ifdef CHECKSUMS
    /* for comparing builds */
    c->print("  check ");
    c->print_dec(fluid_checksum());
    c->print("\r\n");
#endif
    t_sim = t_render = 0;
    frames = 0;
}

const struct app app_fluid = {
    .name = "Stable Fluids",
    .frame_hz = 0,
    .start = start,
    .frame = frame,
    .report = report,
};

APP_HEADER(app_fluid)
