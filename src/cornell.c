/* The Cornell box path tracer (pt.c) as an app; app_cornell.c and app_cornell_glass.c each pick a scene. Each
   frame traces bands of PT_BAND rows on all cores until the frame's deadline, then shows the picture, so the
   buttons stay answered however long a full pass takes.
   The first pass goes coarse to fine as a mosaic of squares, so the whole box appears at once and sharpens. A band
   never takes neighbouring rows: band k of a level or pass takes rows k, k + n, k + 2n, ... for n bands; and the
   bands are not visited in order but a golden-ratio stride apart, so the rows one frame traces are scattered over
   the whole height rather than sweeping down in strips.
   The D-pad turns the box and L1/R1 move it away and closer, as in the teapot viewer, within a range that keeps the
   camera in front of the open side. Each frame the camera moves the picture starts again, so while moving it is
   the mosaic as fine as one frame's tracing gets; when the buttons are let go it goes on refining from there.
   Start goes back to the first view and begins again. */
#include "cornell.h"
#include "pt.h"

#define PT_BAND 8

/* The first pass: at spacing PT_FIRST_BLOCK, every such pixel of every such row; then, halving the spacing b each
   level, the pixels new at that spacing: the odd multiples of b in rows that are multiples of 2b, every multiple
   of b in the other rows. block is the current spacing, 0 once the first pass is done. */
static int block;
/* how many bands of the current level or pass are done */
static int done_bands;

/* the camera (pt_set_camera) and its limits: the room is single walls open towards the camera, so going round it
   would only show the backs of the walls */
static float yaw, pitch, dist, pitch_lo, pitch_hi;   /* the pitch's range is the scene's (pt_default_view) */
#define YAW_MAX 0.52f     /* 30 degrees each way */
#define DIST_MIN 1.0f
#define DIST_MAX 3.0f
static unsigned long last_tick;

static int gcd(int a, int b) {
    while (b) {
        int t = a % b;
        a = b;
        b = t;
    }
    return a;
}

/* a stride through n bands that visits each once and keeps successive ones far apart: about 0.618 n, coprime to n */
static int band_stride(int n) {
    int s = (int)(0.618f * n + 0.5f);
    if (s < 1) s = 1;
    while (gcd(s, n) != 1) s++;
    return s;
}

/* the band the jobs work on: count rows from first, step apart */
static int band_first, band_step, band_count;

static void first_job(int part, int nparts) {
    for (int k = part; k < band_count; k += nparts) {
        int y = band_first + k * band_step;
        if (block < PT_FIRST_BLOCK && y % (2 * block) == 0)
            pt_trace_points(y, block, 2 * block, part);
        else
            pt_trace_points(y, 0, block, part);
    }
}

static void pass_job(int part, int nparts) {
    pt_trace_rows(band_first, band_step, band_count, part, nparts);
}

static void photon_job(int part, int nparts) {
    pt_shoot_photons(part, nparts);
}

/* a new photon map for the next pass, in scenes with caustics */
static void new_photons(const struct core *c) {
    if (!pt_wants_photons()) return;
    c->run_parallel(photon_job);
    pt_build_photon_map();
}

/* traces the next band, of the first pass or a later one */
static void trace_band(const struct core *c) {
    int spacing = block ? block : 1;
    int rows = PT_H / spacing, bands = (rows + PT_BAND - 1) / PT_BAND;
    int band = done_bands * band_stride(bands) % bands;
    band_first = band * spacing;
    band_step = bands * spacing;
    band_count = (rows - band + bands - 1) / bands;
    c->run_parallel(block ? first_job : pass_job);
    if (++done_bands == bands) {
        done_bands = 0;
        int pass_done = !block;
        if (block) {
            block /= 2;
            if (!block) {
                pt_first_pass_done();
                pass_done = 1;
            }
        }
        if (pass_done) new_photons(c);
    }
}

static void row(int y, unsigned int *out, int part) {
    (void)part;
    pt_render_row(y, out);
}

/* a new picture from the current camera */
static void restart(void) {
    pt_set_camera(yaw, pitch, dist);
    pt_restart();
    block = PT_FIRST_BLOCK;
    done_bands = 0;
}

void cornell_start(const struct core *c, unsigned int seed) {
    (void)seed;
    pt_init();
    /* the mesh once: building its bounding volume hierarchy again on every Start would only cost time */
    static int mesh_set;
    if (cornell_mesh && !mesh_set) {
        pt_set_mesh(cornell_mesh);
        mesh_set = 1;
    }
    pt_set_scene(cornell_scene);
    new_photons(c);   /* kept when the camera moves, renewed after each pass */
    yaw = 0.0f;
    pt_default_view(&pitch, &dist, &pitch_lo, &pitch_hi);
    restart();
    last_tick = 0;
}

static float clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

/* moves the camera by the buttons held; whether it moved */
static int move(const struct core *c, unsigned int held) {
    unsigned long now = c->ticks();
    float dt = last_tick ? (float)(now - last_tick) / (float)c->timer_freq : 0.0f;
    if (dt > 0.1f) dt = 0.1f;
    last_tick = now;
    float y = yaw, p = pitch, d = dist;
    /* half the viewer's speed, as the range is narrow */
    if (held & BTN_LEFT) y += 1.6f * dt;
    if (held & BTN_RIGHT) y -= 1.6f * dt;
    if (held & BTN_UP) p += 1.2f * dt;
    if (held & BTN_DOWN) p -= 1.2f * dt;
    if (held & BTN_L1) d *= 1.0f + 1.2f * dt;
    if (held & BTN_R1) d *= 1.0f - 1.2f * dt;
    y = clamp(y, -YAW_MAX, YAW_MAX);
    p = clamp(p, pitch_lo, pitch_hi);
    d = clamp(d, DIST_MIN, DIST_MAX);
    if (y == yaw && p == pitch && d == dist) return 0;
    yaw = y;
    pitch = p;
    dist = d;
    return 1;
}

void cornell_frame(const struct core *c, unsigned int held, unsigned int pressed, unsigned long deadline) {
    if (pressed & BTN_START) cornell_start(c, 0);
    else if (move(c, held)) restart();
    do {
        trace_band(c);
    } while (c->ticks() < deadline);
    c->draw_rows(row);
}

void cornell_report(const struct core *c) {
    c->print("  ");
    c->print_dec(pt_samples());
    c->print(" samples per pixel\r\n");
}
