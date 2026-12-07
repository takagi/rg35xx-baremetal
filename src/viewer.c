/* A model on the CPU: a software rasterizer with a depth buffer and per-vertex (Gouraud) lighting. Each frame
   transforms the vertices on all cores, then lists the triangles under the bands of rows they touch, and each core fills its own bands' lists.
   D-pad turns the model, L1/R1 move it away and closer, A switches between matte, glossy and normals as colours,
   Start resets the view. */
#include "viewer.h"
#include "text.h"
#include "trig.h"

typedef unsigned int uint32_t;
typedef unsigned short uint16_t;
typedef short int16_t;
typedef signed char int8_t;

#define W 640
#define H 480
#define MAX_VERTS 65535   /* as many as make_mesh.py's 16-bit indices reach */
#define FOCAL 659.4f   /* (H / 2) / tan(20 deg): a 40 degree vertical field of view, as in the Cornell box */
#define NEAR 0.05f

/* the model, from make_mesh.py; see that script for the layout */
#define MESH_MAGIC 0x4853454du   /* "MESH" */
static const int16_t *pos;
static const int8_t *nrm;
static const uint16_t *idx;
static int nv, nt;

/* per vertex, after this frame's transform: screen position, 1 / depth (0 behind the camera), diffuse light
   (gamma 2 applied), highlight, normal */
/* where a vertex lands, together in 16 bytes, since sorting the triangles into bands reads these for every triangle */
struct screen { float x, y, iz, pad; };
static struct screen scr[MAX_VERTS] __attribute__((aligned(64)));
static float shade[MAX_VERTS], spec[MAX_VERTS];
static float nx[MAX_VERTS], ny[MAX_VERTS], nz[MAX_VERTS];

static uint32_t image[W * H] __attribute__((aligned(64)));
static float depth[W * H];   /* 1 / depth of what is drawn there; 0 is nothing */

static float yaw, pitch, dist;
static float rot[9];
static int mode;
enum { MATTE, GLOSSY, NORMALS, NMODES };
static const char *const mode_names[NMODES] = {"matte", "glossy", "normals"};

static unsigned long last_tick, t_transform, t_bin, t_raster;
static unsigned int frames;

static void reset_view(void) {
    yaw = viewer_model.yaw;
    pitch = viewer_model.pitch;
    dist = viewer_model.dist;
}

void viewer_start(const struct core *c, unsigned int seed) {
    (void)c;
    (void)seed;
    const unsigned char *mesh = viewer_model.mesh;
    const uint32_t *h = (const uint32_t *)mesh;
    nv = nt = 0;
    if (h[0] == MESH_MAGIC && h[1] <= MAX_VERTS) {
        nv = (int)h[1];
        nt = (int)h[2];
        unsigned long off = 16;
        pos = (const int16_t *)(mesh + off);
        off = (off + 6UL * nv + 3) & ~3UL;
        nrm = (const int8_t *)(mesh + off);
        off = (off + 3UL * nv + 3) & ~3UL;
        idx = (const uint16_t *)(mesh + off);
    }
    reset_view();
    mode = MATTE;
    last_tick = 0;
    t_transform = t_bin = t_raster = 0;
    frames = 0;
}

/* ---------- transform ---------- */

/* view space: camera at the origin looking along +z, y up. A key light from the upper left in front, a weaker
   fill from the right, and a little light from the sky above. */
#define LX (-0.48f)
#define LY 0.64f
#define LZ (-0.60f)
#define FX 0.80f
#define FY (-0.10f)
#define FZ (-0.59f)

static void transform_job(int part, int nparts) {
    const float *r = rot;
    for (int i = nv * part / nparts; i < nv * (part + 1) / nparts; i++) {
        float px = pos[3 * i] * (1.0f / 32767), py = pos[3 * i + 1] * (1.0f / 32767), pz = pos[3 * i + 2] * (1.0f / 32767);
        float x = r[0] * px + r[1] * py + r[2] * pz;
        float y = r[3] * px + r[4] * py + r[5] * pz;
        float z = r[6] * px + r[7] * py + r[8] * pz + dist;
        float qx = nrm[3 * i] * (1.0f / 127), qy = nrm[3 * i + 1] * (1.0f / 127), qz = nrm[3 * i + 2] * (1.0f / 127);
        float mx = r[0] * qx + r[1] * qy + r[2] * qz;
        float my = r[3] * qx + r[4] * qy + r[5] * qz;
        float mz = r[6] * qx + r[7] * qy + r[8] * qz;
        nx[i] = mx;
        ny[i] = my;
        nz[i] = mz;
        float key = mx * LX + my * LY + mz * LZ, fill = mx * FX + my * FY + mz * FZ;
        float light = 0.85f * (key > 0 ? key : 0) + 0.30f * (fill > 0 ? fill : 0) + 0.10f * (0.5f + 0.5f * my);
        shade[i] = __builtin_sqrtf(light > 1 ? 1 : light);
        /* Blinn-Phong for the key light: the normal against the half-way vector between it and the eye */
        float len = __builtin_sqrtf(x * x + y * y + z * z);
        float hx = LX - x / len, hy = LY - y / len, hz = LZ - z / len;
        float h = (mx * hx + my * hy + mz * hz) / __builtin_sqrtf(hx * hx + hy * hy + hz * hz);
        h = h > 0 ? h : 0;
        h *= h; h *= h; h *= h; h *= h;   /* to the 16th */
        spec[i] = h;
        if (z < NEAR) {
            scr[i].iz = 0;
            continue;
        }
        float inv = 1.0f / z;
        scr[i].iz = inv;
        scr[i].x = W / 2 + FOCAL * x * inv;
        scr[i].y = H / 2 - FOCAL * y * inv;
    }
}

/* ---------- rasterize ---------- */

static uint32_t rgb(float r, float g, float b) {
    r = r < 0 ? 0 : r > 1 ? 1 : r;
    g = g < 0 ? 0 : g > 1 ? 1 : g;
    b = b < 0 ? 0 : b > 1 ? 1 : b;
    return 0xff000000u | ((uint32_t)(r * 255) << 16) | ((uint32_t)(g * 255) << 8) | (uint32_t)(b * 255);
}

/* unglazed clay */
#define CLAY_R 0.88f
#define CLAY_G 0.80f
#define CLAY_B 0.70f

/* Triangle t's rows on the screen, the culling folded in: 0 when it is behind the camera, facing away, or off
   the screen. */
static int tri_rows(int t, int *miny, int *maxy) {
    int a = idx[3 * t], b = idx[3 * t + 1], c = idx[3 * t + 2];
    const struct screen *A = &scr[a], *B = &scr[b], *C = &scr[c];
    if (A->iz == 0 || B->iz == 0 || C->iz == 0) return 0;
    float ax = A->x, ay = A->y, bx = B->x, by = B->y, cx = C->x, cy = C->y;
    /* twice the signed area; the model's triangles are counter-clockwise from outside, and with the camera
       looking along +z and the screen's y pointing down, the ones facing the camera come out positive.
       (Negative drew the inside of the far side instead.) */
    float area = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay);
    if (area <= 0) return 0;
    float fminx = ax < bx ? (ax < cx ? ax : cx) : (bx < cx ? bx : cx);
    float fmaxx = ax > bx ? (ax > cx ? ax : cx) : (bx > cx ? bx : cx);
    if ((int)(fminx + 0.5f) > W - 1 || (int)(fmaxx - 0.5f) < 0 || (int)(fminx + 0.5f) > (int)(fmaxx - 0.5f)) return 0;
    float fminy = ay < by ? (ay < cy ? ay : cy) : (by < cy ? by : cy);
    float fmaxy = ay > by ? (ay > cy ? ay : cy) : (by > cy ? by : cy);
    int lo = (int)(fminy + 0.5f), hi = (int)(fmaxy - 0.5f);
    if (lo < 0) lo = 0;
    if (hi > H - 1) hi = H - 1;
    if (lo > hi) return 0;
    *miny = lo;
    *maxy = hi;
    return 1;
}

/* fills the part of triangle t that falls in rows y0..y1-1 */
static void draw_tri(int t, int y0, int y1) {
    int a = idx[3 * t], b = idx[3 * t + 1], c = idx[3 * t + 2];
    float ax = scr[a].x, ay = scr[a].y, bx = scr[b].x, by = scr[b].y, cx = scr[c].x, cy = scr[c].y;
    float za = scr[a].iz, zb = scr[b].iz, zc = scr[c].iz;
    float area = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay);
    float fminy = ay < by ? (ay < cy ? ay : cy) : (by < cy ? by : cy);
    float fmaxy = ay > by ? (ay > cy ? ay : cy) : (by > cy ? by : cy);
    int miny = (int)(fminy + 0.5f), maxy = (int)(fmaxy - 0.5f);
    if (miny < y0) miny = y0;
    if (maxy > y1 - 1) maxy = y1 - 1;
    if (miny > maxy) return;
    float fminx = ax < bx ? (ax < cx ? ax : cx) : (bx < cx ? bx : cx);
    float fmaxx = ax > bx ? (ax > cx ? ax : cx) : (bx > cx ? bx : cx);
    int minx = (int)(fminx + 0.5f), maxx = (int)(fmaxx - 0.5f);
    if (minx < 0) minx = 0;
    if (maxx > W - 1) maxx = W - 1;
    if (minx > maxx) return;
    float inv = 1.0f / area;
    for (int y = miny; y <= maxy; y++) {
        float py = y + 0.5f;
        for (int x = minx; x <= maxx; x++) {
            float px = x + 0.5f;
            /* barycentric weights from the edge functions; all three are >= 0 inside */
            float wa = ((cx - bx) * (py - by) - (cy - by) * (px - bx)) * inv;
            float wb = ((ax - cx) * (py - cy) - (ay - cy) * (px - cx)) * inv;
            float wc = 1.0f - wa - wb;
            if (wa < 0 || wb < 0 || wc < 0) continue;
            float z = wa * za + wb * zb + wc * zc;
            int p = y * W + x;
            if (z <= depth[p]) continue;
            depth[p] = z;
            if (mode == NORMALS) {
                image[p] = rgb(0.5f + 0.5f * (wa * nx[a] + wb * nx[b] + wc * nx[c]),
                               0.5f + 0.5f * (wa * ny[a] + wb * ny[b] + wc * ny[c]),
                               0.5f - 0.5f * (wa * nz[a] + wb * nz[b] + wc * nz[c]));
            } else {
                float s = wa * shade[a] + wb * shade[b] + wc * shade[c];
                float g = mode == GLOSSY ? 0.55f * (wa * spec[a] + wb * spec[b] + wc * spec[c]) : 0.0f;
                image[p] = rgb(CLAY_R * s + g, CLAY_G * s + g, CLAY_B * s + g);
            }
        }
    }
}

/* Binning. The screen is cut into NBANDS bands of rows, dealt out to the cores in turn (band k to core
   k % nparts), so the model in the middle of the screen is shared evenly. Before drawing, each core takes a share
   of the triangles and lists each one under every band it touches, in two passes: count, then, once core 0 has
   laid the lists out end to end, fill. Each core then draws only its own bands' lists. A band's list keeps the
   model's order (makers 0, 1, ... in turn, each in order), so the picture is the same as drawing every triangle. */
#define NBANDS 16
#define BAND_ROWS (H / NBANDS)
#define MAX_TRIS 131072
#define MAX_ENTRIES (4 * MAX_TRIS)
static unsigned char band_lo[MAX_TRIS], band_hi[MAX_TRIS];   /* band_lo > band_hi: drawn nowhere */
static unsigned int band_count[CORE_MAX_PARTS][NBANDS], band_at[CORE_MAX_PARTS][NBANDS];
static unsigned int band_start[CORE_MAX_PARTS][NBANDS];
static unsigned int entries[MAX_ENTRIES];
static int binned;   /* 0 when the lists would not fit: every core then looks at every triangle */

static void count_job(int part, int nparts) {
    unsigned int *count = band_count[part];
    for (int k = 0; k < NBANDS; k++) count[k] = 0;
    for (int t = nt * part / nparts; t < nt * (part + 1) / nparts; t++) {
        int miny, maxy;
        if (!tri_rows(t, &miny, &maxy)) {
            band_lo[t] = 1;
            band_hi[t] = 0;
            continue;
        }
        int lo = miny / BAND_ROWS, hi = maxy / BAND_ROWS;
        band_lo[t] = (unsigned char)lo;
        band_hi[t] = (unsigned char)hi;
        for (int k = lo; k <= hi; k++) count[k]++;
    }
}

static void fill_job(int part, int nparts) {
    unsigned int *at = band_at[part];
    for (int k = 0; k < NBANDS; k++) at[k] = band_start[part][k];
    for (int t = nt * part / nparts; t < nt * (part + 1) / nparts; t++)
        for (int k = band_lo[t]; k <= band_hi[t]; k++) entries[at[k]++] = (unsigned int)t;
}

static int nmakers;   /* how many parts the last count_job ran in */
static void count_parts(int part, int nparts) {
    if (part == 0) nmakers = nparts;
    count_job(part, nparts);
}

static void bin(const struct core *c) {
    c->run_parallel(count_parts);
    /* band by band, each maker's list after the one before, so a band's lists sit together */
    unsigned int total = 0;
    for (int k = 0; k < NBANDS; k++)
        for (int m = 0; m < nmakers; m++) {
            band_start[m][k] = total;
            total += band_count[m][k];
        }
    binned = total <= MAX_ENTRIES;
    if (binned) c->run_parallel(fill_job);
}

static void raster_job(int part, int nparts) {
    for (int k = part; k < NBANDS; k += nparts) {
        int y0 = k * BAND_ROWS, y1 = y0 + BAND_ROWS;
        /* clear the band: black, and nothing in depth */
        for (int y = y0; y < y1; y++) {
            for (int x = 0; x < W; x++) {
                image[y * W + x] = 0xff000000u;
                depth[y * W + x] = 0;
            }
        }
        if (binned) {
            /* the band's lists, maker after maker, sit together from maker 0's start */
            unsigned int e0 = band_start[0][k], e1 = band_start[nmakers - 1][k] + band_count[nmakers - 1][k];
            for (unsigned int e = e0; e < e1; e++) draw_tri((int)entries[e], y0, y1);
        } else {
            for (int t = 0; t < nt; t++) {
                int miny, maxy;
                if (tri_rows(t, &miny, &maxy) && miny < y1 && maxy >= y0) draw_tri(t, y0, y1);
            }
        }
    }
}

static void row(int y, unsigned int *out, int part) {
    (void)part;
    const uint32_t *src = &image[y * W];
    for (int x = 0; x < W; x++) out[x] = src[x];
}

static void text(int x, int y, const char *s, uint32_t fg) {
    for (; *s; s++, x += 9)
        text_char((volatile unsigned int *)image, W, x, y, (unsigned char)*s, fg, 0xff000000u, 1, 1);
}

void viewer_frame(const struct core *c, unsigned int held, unsigned int pressed, unsigned long deadline) {
    (void)deadline;
    unsigned long now = c->ticks();
    float dt = last_tick ? (float)(now - last_tick) / (float)c->timer_freq : 0.0f;
    if (dt > 0.1f) dt = 0.1f;
    last_tick = now;

    /* a steady half turn a second, tilting at three quarters of that */
    if (held & BTN_LEFT) yaw += 3.2f * dt;
    if (held & BTN_RIGHT) yaw -= 3.2f * dt;
    if (held & BTN_UP) pitch += 2.4f * dt;
    if (held & BTN_DOWN) pitch -= 2.4f * dt;
    if (pitch > 1.5f) pitch = 1.5f;
    if (pitch < -1.5f) pitch = -1.5f;
    if (held & BTN_L1) dist *= 1.0f + 1.2f * dt;
    if (held & BTN_R1) dist *= 1.0f - 1.2f * dt;
    if (dist < 1.4f) dist = 1.4f;
    if (dist > 8.0f) dist = 8.0f;
    if (pressed & BTN_A) mode = (mode + 1) % NMODES;
    if (pressed & BTN_START) reset_view();

    /* turn about the vertical axis, then tilt about the horizontal one */
    float cy = cos_(yaw), sy_ = sin_(yaw), cp = cos_(pitch), sp = sin_(pitch);
    float r[9] = {cy, 0, sy_, sp * sy_, cp, -sp * cy, -cp * sy_, sp, cp * cy};
    for (int k = 0; k < 9; k++) rot[k] = r[k];

    unsigned long a = c->ticks();
    c->run_parallel(transform_job);
    unsigned long b = c->ticks();
    binned = 0;
    if (nt <= MAX_TRIS) bin(c);
    unsigned long d = c->ticks();
    c->run_parallel(raster_job);
    t_transform += b - a;
    t_bin += d - b;
    t_raster += c->ticks() - d;
    frames++;

    if (!nt) text(16, 224, "no model linked in", 0xffff6060u);
    text(8, H - 20, viewer_model.credit, 0xff8a8f99u);
    c->draw_rows(row);
}

static void print_ms(const struct core *c, const char *label, unsigned long dt) {
    unsigned long us = dt * 1000000UL / c->timer_freq / frames;
    c->print(label);
    c->print_dec(us / 1000);
    c->print(".");
    c->print_dec((us % 1000) / 100);
    c->print(" ms");
}

void viewer_report(const struct core *c) {
    if (!frames) return;
    print_ms(c, "  transform ", t_transform);
    print_ms(c, ", bin ", t_bin);
    print_ms(c, ", raster ", t_raster);
    c->print(", ");
    c->print_dec((unsigned long)nt);
    c->print(" triangles, ");
    c->print(mode_names[mode]);
    c->print("\r\n");
    t_transform = t_bin = t_raster = 0;
    frames = 0;
}
