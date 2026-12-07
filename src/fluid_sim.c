#include "fluid_sim.h"

#define SIZE ((NX + 2) * (NY + 2))
#define IX(i, j) ((i) + (NX + 2) * (j))

/* the time step: 0.1 made sense at 37 fps; at 59 the same pace takes 0.0625 */
#ifndef DT
#define DT 0.0625f
#endif
/* smoke kept per step. 0.994 at a step of 0.1; at 0.0625, 0.994^0.625 = 0.99625 left the smoke 2.5% brighter
   (mean pixel over 300 s on the PC), since more, shorter steps smear it wider, so a little less: 0.9961 matches */
#ifndef DENS_DECAY
#define DENS_DECAY 0.9961f
#endif
#ifndef VORT_EPS
#define VORT_EPS 1.0f
#endif
#ifndef PALETTE
#define PALETTE 0
#endif
#ifndef SRC_R
#define SRC_R 8
#endif
#ifndef SRC_DENS
#define SRC_DENS 1.0f
#endif
#ifndef SRC_VEL
#define SRC_VEL 0.3f
#endif
#ifndef SRC_JITTER
#define SRC_JITTER 0.0f
#endif
/* the smoke emitter is stretched upward by this many pixels, just over the ~14px the jet moves per frame;
   longer also stamps smoke onto fluid drawn in from the sides, which needs a faster decay to compensate */
#ifndef SRC_LEN
#define SRC_LEN 16
#endif

#define SCALE (FLUID_W / NX)

static float u_buf[SIZE], v_buf[SIZE], u_prev_buf[SIZE], v_prev_buf[SIZE];
static float curl[SIZE];
/* smoke density at full screen resolution, advected by the coarse velocity field */
static float dens_buf[FLUID_W * FLUID_H], dens_prev_buf[FLUID_W * FLUID_H];

static float *u = u_buf, *v = v_buf, *u_prev = u_prev_buf, *v_prev = v_prev_buf;
static float *dens = dens_buf, *dens_prev = dens_prev_buf;

static const float dt = DT;

unsigned long fluid_phase_ticks[NPHASES];

#define TIMED(phase, stmt) do { \
        unsigned long t_ = fluid_ticks(); \
        stmt; \
        fluid_phase_ticks[phase] += fluid_ticks() - t_; \
    } while (0)

static void swap_ptr(float **a, float **b) {
    float *t = *a;
    *a = *b;
    *b = t;
}

static void set_bnd(int b, float *x) {
    for (int i = 1; i <= NX; i++) {
        x[IX(i, 0)]      = (b == 2) ? -x[IX(i, 1)]  : x[IX(i, 1)];
        x[IX(i, NY + 1)] = (b == 2) ? -x[IX(i, NY)] : x[IX(i, NY)];
    }
    for (int j = 1; j <= NY; j++) {
        x[IX(0, j)]      = (b == 1) ? -x[IX(1, j)]  : x[IX(1, j)];
        x[IX(NX + 1, j)] = (b == 1) ? -x[IX(NX, j)] : x[IX(NX, j)];
    }
    x[IX(0, 0)]           = 0.5f * (x[IX(1, 0)]      + x[IX(0, 1)]);
    x[IX(0, NY + 1)]      = 0.5f * (x[IX(1, NY + 1)] + x[IX(0, NY)]);
    x[IX(NX + 1, 0)]      = 0.5f * (x[IX(NX, 0)]     + x[IX(NX + 1, 1)]);
    x[IX(NX + 1, NY + 1)] = 0.5f * (x[IX(NX, NY + 1)]+ x[IX(NX + 1, NY)]);
}

static void advect(int b, float *d, float *d0, float *uu, float *vv) {
    for (int j = 1; j <= NY; j++) {
        for (int i = 1; i <= NX; i++) {
            float x = i - dt * NX * uu[IX(i, j)];
            float y = j - dt * NY * vv[IX(i, j)];
            if (x < 0.5f) x = 0.5f;
            if (x > NX + 0.5f) x = NX + 0.5f;
            if (y < 0.5f) y = 0.5f;
            if (y > NY + 0.5f) y = NY + 0.5f;
            int i0 = (int)x, i1 = i0 + 1;
            int j0 = (int)y, j1 = j0 + 1;
            float s1 = x - i0, s0 = 1 - s1;
            float t1 = y - j0, t0 = 1 - t1;
            d[IX(i, j)] = s0 * (t0 * d0[IX(i0, j0)] + t1 * d0[IX(i0, j1)]) +
                          s1 * (t0 * d0[IX(i1, j0)] + t1 * d0[IX(i1, j1)]);
        }
    }
    set_bnd(b, d);
}

/* Every part waits here until all nparts have arrived. fluid_run_parallel runs the parts at the same time, so
   this never waits on a part that has not started. */
static unsigned int barrier_count, barrier_gen;

static void barrier(int nparts) {
    if (nparts == 1) return;
    unsigned int gen = __atomic_load_n(&barrier_gen, __ATOMIC_ACQUIRE);
    if (__atomic_add_fetch(&barrier_count, 1, __ATOMIC_ACQ_REL) == (unsigned int)nparts) {
        __atomic_store_n(&barrier_count, 0, __ATOMIC_RELAXED);
        __atomic_store_n(&barrier_gen, gen + 1, __ATOMIC_RELEASE);
    } else {
        while (__atomic_load_n(&barrier_gen, __ATOMIC_ACQUIRE) == gen) { }
    }
}

/* set_bnd for rows j0..j1-1 only: their two side cells, and the top or bottom row when the band touches it.
   Each side cell copies a cell of its own row, and the top and bottom rows copy rows 1 and NY, so a part only
   reads what it wrote itself. The corners read the top or bottom row and a side cell, both the same part's. */
static void set_bnd_rows(int b, float *x, int j0, int j1) {
    for (int j = j0; j < j1; j++) {
        x[IX(0, j)]      = (b == 1) ? -x[IX(1, j)]  : x[IX(1, j)];
        x[IX(NX + 1, j)] = (b == 1) ? -x[IX(NX, j)] : x[IX(NX, j)];
    }
    if (j0 == 1) {
        for (int i = 1; i <= NX; i++) x[IX(i, 0)] = (b == 2) ? -x[IX(i, 1)] : x[IX(i, 1)];
        x[IX(0, 0)]      = 0.5f * (x[IX(1, 0)]  + x[IX(0, 1)]);
        x[IX(NX + 1, 0)] = 0.5f * (x[IX(NX, 0)] + x[IX(NX + 1, 1)]);
    }
    if (j1 == NY + 1) {
        for (int i = 1; i <= NX; i++) x[IX(i, NY + 1)] = (b == 2) ? -x[IX(i, NY)] : x[IX(i, NY)];
        x[IX(0, NY + 1)]      = 0.5f * (x[IX(1, NY + 1)]  + x[IX(0, NY)]);
        x[IX(NX + 1, NY + 1)] = 0.5f * (x[IX(NX, NY + 1)] + x[IX(NX + 1, NY)]);
    }
}

/* the fields project_rows works on, set by project() before it starts the parts */
static float *pj_u, *pj_v, *pj_p, *pj_div;

/* one Gauss-Seidel half-sweep over the cells of one colour, (i + j) even or odd, in rows j0..j1-1. A cell's four
   neighbours are all the other colour, so the cells of one colour do not depend on each other. */
static void relax_colour(float *p, const float *divg, int colour, int j0, int j1) {
    for (int j = j0; j < j1; j++) {
        for (int i = 2 - ((j + colour) & 1); i <= NX; i += 2) {
            p[IX(i, j)] = (divg[IX(i, j)] + p[IX(i - 1, j)] + p[IX(i + 1, j)] +
                           p[IX(i, j - 1)] + p[IX(i, j + 1)]) * 0.25f;
        }
    }
}

/* Each part takes a band of rows. The pressure is solved red-black: all of one colour, then all of the other,
   with every part waiting for the rest in between, since the cells of a colour next to a band's edge read the
   neighbouring band's. The result does not depend on how many parts there are. */
static void project_rows(int part, int nparts) {
    float *uu = pj_u, *vv = pj_v, *p = pj_p, *divg = pj_div;
    int j0 = 1 + NY * part / nparts, j1 = 1 + NY * (part + 1) / nparts;
    for (int j = j0; j < j1; j++) {
        for (int i = 1; i <= NX; i++) {
            divg[IX(i, j)] = -0.5f * ((uu[IX(i + 1, j)] - uu[IX(i - 1, j)]) / NX +
                                       (vv[IX(i, j + 1)] - vv[IX(i, j - 1)]) / NY);
            p[IX(i, j)] = 0;
        }
    }
    set_bnd_rows(0, divg, j0, j1);
    set_bnd_rows(0, p, j0, j1);
    barrier(nparts);
    for (int k = 0; k < 20; k++) {
        relax_colour(p, divg, 0, j0, j1);
        barrier(nparts);
        relax_colour(p, divg, 1, j0, j1);
        set_bnd_rows(0, p, j0, j1);
        barrier(nparts);
    }
    for (int j = j0; j < j1; j++) {
        for (int i = 1; i <= NX; i++) {
            uu[IX(i, j)] -= 0.5f * NX * (p[IX(i + 1, j)] - p[IX(i - 1, j)]);
            vv[IX(i, j)] -= 0.5f * NY * (p[IX(i, j + 1)] - p[IX(i, j - 1)]);
        }
    }
    /* the corners also read row 1's or row NY's side cell, which this part has just written */
    set_bnd_rows(1, uu, j0, j1);
    set_bnd_rows(2, vv, j0, j1);
}

static void project(float *uu, float *vv, float *p, float *divg) {
    pj_u = uu;
    pj_v = vv;
    pj_p = p;
    pj_div = divg;
    fluid_run_parallel(project_rows);
}

/* Fedkiw et al. 2001: push velocity toward vortex centers to undo numerical smoothing of small swirls. */
static void vorticity_confinement(void) {
    if (VORT_EPS <= 0.0f) return;
    for (int j = 1; j <= NY; j++)
        for (int i = 1; i <= NX; i++)
            curl[IX(i, j)] = 0.5f * NX * (v[IX(i + 1, j)] - v[IX(i - 1, j)]) -
                             0.5f * NY * (u[IX(i, j + 1)] - u[IX(i, j - 1)]);
    for (int j = 2; j < NY; j++) {
        for (int i = 2; i < NX; i++) {
            float gx = 0.5f * NX * (__builtin_fabsf(curl[IX(i + 1, j)]) - __builtin_fabsf(curl[IX(i - 1, j)]));
            float gy = 0.5f * NY * (__builtin_fabsf(curl[IX(i, j + 1)]) - __builtin_fabsf(curl[IX(i, j - 1)]));
            float len = __builtin_sqrtf(gx * gx + gy * gy) + 1e-5f;
            float w = curl[IX(i, j)];
            u[IX(i, j)] += dt * VORT_EPS * (gy / len) * w / NX;
            v[IX(i, j)] -= dt * VORT_EPS * (gx / len) * w / NY;
        }
    }
}

/* inviscid: no velocity diffusion step */
static void vel_step(void) {
    TIMED(PHASE_PRESSURE, project(u, v, u_prev, v_prev));
    swap_ptr(&u_prev, &u);
    swap_ptr(&v_prev, &v);
    TIMED(PHASE_ADVECT_VEL, advect(1, u, u_prev, u_prev, v_prev); advect(2, v, v_prev, u_prev, v_prev));
    TIMED(PHASE_PRESSURE, project(u, v, u_prev, v_prev));
}

/* Coarse cell i's center sits at pixel x = (i - 0.5) * SCALE, so pixel px maps to grid x = (px + 0.5) / SCALE + 0.5.
   That stays inside [0.5, NX + 0.5], so no clamping is needed when interpolating the coarse field. */
static int px_i0[FLUID_W], py_j0[FLUID_H];
static float px_s1[FLUID_W], py_t1[FLUID_H];
/* one pair of interpolated velocity rows per part of fluid_run_parallel, so parts never share one */
static float u_rows[FLUID_MAX_PARTS][FLUID_W] __attribute__((aligned(64)));
static float v_rows[FLUID_MAX_PARTS][FLUID_W] __attribute__((aligned(64)));

static void build_pixel_maps(void) {
    for (int px = 0; px < FLUID_W; px++) {
        float gx = (px + 0.5f) / SCALE + 0.5f;
        px_i0[px] = (int)gx;
        px_s1[px] = gx - (int)gx;
    }
    for (int py = 0; py < FLUID_H; py++) {
        float gy = (py + 0.5f) / SCALE + 0.5f;
        py_j0[py] = (int)gy;
        py_t1[py] = gy - (int)gy;
    }
}

static void velocity_row(int py, float *u_row, float *v_row) {
    float u_col[NX + 2], v_col[NX + 2];
    int j0 = py_j0[py];
    float t1 = py_t1[py], t0 = 1.0f - t1;
    for (int i = 0; i <= NX + 1; i++) {
        u_col[i] = t0 * u[IX(i, j0)] + t1 * u[IX(i, j0 + 1)];
        v_col[i] = t0 * v[IX(i, j0)] + t1 * v[IX(i, j0 + 1)];
    }
    for (int px = 0; px < FLUID_W; px++) {
        int i0 = px_i0[px];
        float s1 = px_s1[px], s0 = 1.0f - s1;
        u_row[px] = s0 * u_col[i0] + s1 * u_col[i0 + 1];
        v_row[px] = s0 * v_col[i0] + s1 * v_col[i0 + 1];
    }
}

/* Semi-Lagrangian advection of the full-resolution density, with the per-frame decay folded in.
   Each part takes a band of rows; it only reads dens_prev and the velocity, so the bands are independent. */
static void dens_rows(int part, int nparts) {
    const float kx = dt * NX * SCALE, ky = dt * NY * SCALE;
    float *u_row = u_rows[part], *v_row = v_rows[part];
    int y0 = FLUID_H * part / nparts, y1 = FLUID_H * (part + 1) / nparts;
    for (int py = y0; py < y1; py++) {
        velocity_row(py, u_row, v_row);
        float *out = dens + py * FLUID_W;
        for (int px = 0; px < FLUID_W; px++) {
            float x = __builtin_fminf(__builtin_fmaxf(px - kx * u_row[px], 0.0f), FLUID_W - 1.001f);
            float y = __builtin_fminf(__builtin_fmaxf(py - ky * v_row[px], 0.0f), FLUID_H - 1.001f);
            int x0 = (int)x, y0 = (int)y;
            float s1 = x - x0, t1 = y - y0;
            const float *p = dens_prev + y0 * FLUID_W + x0;
            out[px] = DENS_DECAY * ((1 - s1) * ((1 - t1) * p[0] + t1 * p[FLUID_W]) +
                                    s1 * ((1 - t1) * p[1] + t1 * p[FLUID_W + 1]));
        }
    }
}

static void dens_step(void) {
    swap_ptr(&dens_prev, &dens);
    fluid_run_parallel(dens_rows);
}

static unsigned int rng_state = 0x12345678u;

static float rand_signed(void) {
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return (float)(rng_state & 0xFFFFu) / 65535.0f - 0.5f;
}

/* Round emitter near the bottom: density and upward velocity are set (not accumulated) so they stay bounded. */
static void add_source(void) {
    int cx = NX / 2, cy = NY - SRC_R - 2;
    float jitter = SRC_JITTER * rand_signed();
    for (int dy = -SRC_R; dy <= SRC_R; dy++) {
        for (int dx = -SRC_R; dx <= SRC_R; dx++) {
            int r2 = dx * dx + dy * dy;
            if (r2 > SRC_R * SRC_R) continue;
            if (cx + dx < 1 || cx + dx > NX || cy + dy < 1 || cy + dy > NY) continue;
            float w = 1.0f - (float)r2 / (SRC_R * SRC_R + 1);
            int k = IX(cx + dx, cy + dy);
            v[k] = v[k] * (1.0f - w) - SRC_VEL * w;
            u[k] += jitter * w;
        }
    }
    /* Smoke is stamped in a capsule: a circle stretched upward along the jet. A circle restamped every frame
       left a ring wherever smoke had moved on by one frame's travel, which showed up as stripes. Along the straight
       part the weight depends only on dx, so every parcel crossing it ends up with the same value. */
    const int R = SRC_R * SCALE;
    const float pcx = (cx - 1) * SCALE + SCALE * 0.5f, pcy = (cy - 1) * SCALE + SCALE * 0.5f;
    const float ptop = pcy - SRC_LEN;
    for (int py = (int)ptop - R; py <= (int)pcy + R; py++) {
        for (int px = (int)pcx - R; px <= (int)pcx + R; px++) {
            float dx = px + 0.5f - pcx, y = py + 0.5f;
            float dy = y < ptop ? y - ptop : (y > pcy ? y - pcy : 0.0f);
            float r2 = dx * dx + dy * dy;
            if (r2 > (float)(R * R)) continue;
            if (px < 0 || px >= FLUID_W || py < 0 || py >= FLUID_H) continue;
            float w = 1.0f - r2 / (R * R + 1);
            float *d = &dens[py * FLUID_W + px];
            if (*d < SRC_DENS * w) *d = SRC_DENS * w;
        }
    }
}

/* ---------- palette ---------- */

struct stop { float t; unsigned char r, g, b; };

#if PALETTE == 2   /* monokai pro */
static const struct stop main_stops[] = {
    {0.00f, 0x00, 0x00, 0x00}, {0.25f, 0x50, 0x3c, 0x8c}, {0.45f, 0xab, 0x9d, 0xf2},
    {0.65f, 0xff, 0x61, 0x88}, {0.85f, 0xfc, 0x98, 0x67}, {1.00f, 0xff, 0xd8, 0x66},
};
#else              /* fire */
static const struct stop main_stops[] = {
    {0.00f, 0x00, 0x00, 0x00}, {0.30f, 0x80, 0x08, 0x00}, {0.55f, 0xff, 0x50, 0x00},
    {0.80f, 0xff, 0xc8, 0x20}, {1.00f, 0xff, 0xff, 0xff},
};
#endif
static const struct stop ice_stops[] = {
    {0.00f, 0x00, 0x00, 0x00}, {0.30f, 0x0a, 0x1a, 0x5c}, {0.60f, 0x1e, 0x8c, 0xd2},
    {0.85f, 0x8c, 0xf0, 0xff}, {1.00f, 0xff, 0xff, 0xff},
};
#define NSTOPS(a) ((int)(sizeof(a) / sizeof((a)[0])))

static unsigned int main_palette[256], ice_palette[256];

static void build_palette(unsigned int *palette, const struct stop *stops, int nstops) {
    for (int n = 0; n < 256; n++) {
        float t = n / 255.0f;
        int s = 0;
        while (s < nstops - 2 && t > stops[s + 1].t) s++;
        float f = (t - stops[s].t) / (stops[s + 1].t - stops[s].t);
        if (f < 0.0f) f = 0.0f;
        if (f > 1.0f) f = 1.0f;
        unsigned int r = (unsigned int)(stops[s].r + f * (stops[s + 1].r - stops[s].r) + 0.5f);
        unsigned int g = (unsigned int)(stops[s].g + f * (stops[s + 1].g - stops[s].g) + 0.5f);
        unsigned int b = (unsigned int)(stops[s].b + f * (stops[s + 1].b - stops[s].b) + 0.5f);
        palette[n] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }
}

/* how the smoke is coloured; fluid_next_style() cycles through these in order */
enum { STYLE_DENSITY, STYLE_ICE, STYLE_SPEED, NSTYLES };
static int style = STYLE_DENSITY;

/* in STYLE_SPEED, a parcel moving this many pixels per frame gets the top of the palette (the jet moves ~14 per
   0.1 of time) */
#define SPEED_FULL (15.0f * DT / 0.1f)

/* ---------- public ---------- */

void fluid_init(void) {
    for (unsigned int k = 0; k < SIZE; k++)
        u_buf[k] = v_buf[k] = u_prev_buf[k] = v_prev_buf[k] = curl[k] = 0.0f;
    fluid_clear_density();
    build_pixel_maps();
    build_palette(main_palette, main_stops, NSTOPS(main_stops));
    build_palette(ice_palette, ice_stops, NSTOPS(ice_stops));
}

void fluid_next_style(void) {
    style = (style + 1) % NSTYLES;
}

void fluid_clear_density(void) {
    for (unsigned int k = 0; k < FLUID_W * FLUID_H; k++)
        dens_buf[k] = dens_prev_buf[k] = 0.0f;
}

void fluid_step(void) {
    TIMED(PHASE_SOURCE, add_source());
    TIMED(PHASE_VORTICITY, vorticity_confinement());
    vel_step();
    TIMED(PHASE_DENS, dens_step());
}

unsigned int fluid_checksum(void) {
    const unsigned int *w = (const unsigned int *)dens;
    unsigned int h = 2166136261u;
    for (unsigned int k = 0; k < FLUID_W * FLUID_H; k++)
        h = (h ^ w[k]) * 16777619u;
    return h;
}

void fluid_velocity_at(float px, float py, float *dx, float *dy) {
    float gx = px / SCALE + 0.5f, gy = py / SCALE + 0.5f;
    gx = __builtin_fminf(__builtin_fmaxf(gx, 0.5f), NX + 0.499f);
    gy = __builtin_fminf(__builtin_fmaxf(gy, 0.5f), NY + 0.499f);
    int i0 = (int)gx, j0 = (int)gy;
    float s1 = gx - i0, t1 = gy - j0;
    float uu = (1 - s1) * ((1 - t1) * u[IX(i0, j0)] + t1 * u[IX(i0, j0 + 1)]) +
               s1 * ((1 - t1) * u[IX(i0 + 1, j0)] + t1 * u[IX(i0 + 1, j0 + 1)]);
    float vv = (1 - s1) * ((1 - t1) * v[IX(i0, j0)] + t1 * v[IX(i0, j0 + 1)]) +
               s1 * ((1 - t1) * v[IX(i0 + 1, j0)] + t1 * v[IX(i0 + 1, j0 + 1)]);
    *dx = dt * NX * SCALE * uu;
    *dy = dt * NY * SCALE * vv;
}

void fluid_render_row(int y, unsigned int *out, int part) {
    const float *d = dens + y * FLUID_W;
    if (style != STYLE_SPEED) {
        const unsigned int *palette = style == STYLE_ICE ? ice_palette : main_palette;
        for (int x = 0; x < FLUID_W; x++) {
            float c = d[x];
            if (c < 0.0f) c = 0.0f;
            if (c > 1.0f) c = 1.0f;
            out[x] = palette[(int)(c * 255.0f)];
        }
        return;
    }
    /* speed picks the colour and density scales its brightness: the fast jet glows, smoke that has settled dims */
    const float kx = dt * NX * SCALE, ky = dt * NY * SCALE;
    float *u_row = u_rows[part], *v_row = v_rows[part];
    velocity_row(y, u_row, v_row);
    for (int x = 0; x < FLUID_W; x++) {
        float c = d[x];
        if (c < 0.0f) c = 0.0f;
        if (c > 1.0f) c = 1.0f;
        float vx = kx * u_row[x], vy = ky * v_row[x];
        float sp = __builtin_sqrtf(__builtin_sqrtf(vx * vx + vy * vy) * (1.0f / SPEED_FULL));
        if (sp > 1.0f) sp = 1.0f;
        unsigned int p = main_palette[(int)(sp * 255.0f)];
        unsigned int r = ((p >> 16) & 0xFF) * c, g = ((p >> 8) & 0xFF) * c, b = (p & 0xFF) * c;
        out[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }
}
