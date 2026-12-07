/* The volume: the side buttons, the codec's LINEOUT volume, and the bar that shows it (volume.h).

   A button held down dents the screen's left edge where it is (upper part for Vol+, lower for Vol-), as if it
   pushed the glass: a black hollow, deepest at the button and rounding off either side, over the app's picture;
   it stays in while the button is held and springs back when it is let go. The bar, a capsule down the edge, comes
   in over it and is pushed sideways with it. Three springs move them, each a mass on a damped spring stepped at
   240 Hz whatever the frame rate: the dent; the stretch, which lengthens the bar at the end pushed past, and keeps
   it long, and thinner for it, while the button is held there; and the
   slide, which brings the bar in from off the edge and takes it away. The level's fill eases to its new height.

   They are drawn on a channel of their own, blended over the app's picture by the display engine: U-Boot left its
   first UI channel showing the framebuffer on the blender's pipe 0, and the second UI channel, put on pipe 1, shows
   our picture of the left edge, premultiplied ARGB, clear but for the bar, its shadow and the dent. So the app draws
   as it likes, the bar never flickers, and what the app draws under it shows through at once. Two buffers take
   turns, one shown while the other is drawn. The channel and the pipe stay on from the start, showing a clear
   buffer while the bar is away: turning them on and off, some registers take effect at once and some at the next
   frame, and the frame between showed black for a moment. */

#include "volume.h"
#include "audio.h"
#include "cache.h"

#define LEVELS        15     /* 0 silent, 15 full: LINEOUT 0x1f, 3 dB less a step */
#define DEFAULT_LEVEL 4      /* -33 dB: the amp at 3.3 V is loud, and the speaker close */

/* the bar when shown and at rest, in pixels */
#define BAR_X  8.0f 
#define BAR_W  7.0f 
#define BAR_H  160.0f
/* the side buttons' middles, in screen rows (measured against a ruler on the device): the dent goes in at the
   one held, and the bar is centred between them */
#define VOL_UP_ROW   80.0f
#define VOL_DOWN_ROW 180.0f

#define SHADOW       10.0f     /* how far the soft shadow round it spreads */
#define SHADOW_ALPHA 0.26f

#define TRACK_COLOUR 0xff6a6a74u   /* the glass's tint */
#define GLASS_R   3                /* the blur: a box this far either side, twice over */
#define GLASS_MIX 150              /* /256 of the glass that is the blurred picture, the rest the tint */
#define GLASS_W   32               /* the most columns it covers */
#define FILL_COLOUR  0xfff6f6fau

/* the dent: how far it reaches along the edge either side of its middle */
#define DENT_REACH 30.0f   /* where it is down to 1/e of its depth, either side of its middle */
#define DENT_HELD  6.0f    /* how far in while a button is held */

/* the stretch: how much longer while a button is held past its end */
#define STRETCH_HELD 16.0f
#define FOLLOW       0.3f    /* how much of it the other end moves along */

/* the part of the screen the bar and the dent can reach, which the layer covers: its rows, and columns from the
   left edge */
#define REG_TOP 0
#define REG_ROWS 272
#define REG_COLS 64
#define DENT_COLOUR 0xff000000u

/* the display engine's UI channels (DE 3.3, 0x20000 apart), each four layers of eight registers (attributes, size,
   where, pitch, address, ...) and the size it puts out at +0x88; the first shows the framebuffer, the second is
   ours. Found on the device */
#define UI_CHAN(c) ((volatile uint32_t *)(0x011c1000UL + 0x20000UL * (c)))
#define FB_LAYER UI_CHAN(0)
#define BAR_LAYER UI_CHAN(1)
#define CH_SIZE (0x88 / 4)
/* the blender: pipes on (bit 8 + n), pipe n's size and place, which channel each pipe takes (4 bits each) and
   which are premultiplied */
#define BLD ((volatile uint32_t *)0x01281000UL)
#define BLD_CTL 0
#define BLD_SIZE1 (0x18 / 4)
#define BLD_COORD1 (0x1c / 4)
#define BLD_ROUTE (0x80 / 4)
#define BLD_PREMUL (0x84 / 4)
#define L_ATTR 0
#define L_SIZE 1
#define L_COORD 2
#define L_PITCH 3
#define L_ADDR 4
#define ATTR_ON 0xff010001u   /* on, ARGB8888, premultiplied, by each pixel's alpha */

static int usable;
static volatile uint32_t *fb;          /* the app's picture, read under the bar for its frosted glass */
static int fb_w;
static uint64_t freq, last_t, last_press, repeat_at;
static unsigned prev_keys;
static int level = DEFAULT_LEVEL;

static float fill;                    /* the fill shown, 0..1 */
static float slide, slide_to;         /* 0 out of sight, 1 in place */
static float dent, dent_v, dent_y;    /* how far in, at which row */
static float dent_to;                 /* where it settles: in while a button is held */
static float stretch, stretch_v;      /* how much longer */
static int stretch_end;               /* +1 the top, -1 the bottom */
static int pushing;                   /* the button held past that end: +1 Vol+ at the top, -1 Vol- at the bottom */
static int shown;                     /* the layer shows hud, not clear */
static uint32_t hud[2][REG_ROWS][REG_COLS] __attribute__((aligned(64)));
static uint32_t clear[REG_ROWS][REG_COLS] __attribute__((aligned(64)));
static int back;                      /* the buffer being drawn */

static float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

static void set_level(int n) {
    level = n;
    audio_lineout(n ? 2 * n + 1 : 0);   /* 15 -> 0x1f (0 dB), 1 -> 0x03 (-42 dB), 0 -> mute */
}

void volume_init(volatile uint32_t *framebuffer, int width, int height, uint64_t timer_freq) {
    /* only if the first channel's layer 0 is on, showing this framebuffer at this size, on pipe 0 alone */
    volatile uint32_t *l0 = FB_LAYER;
    uint32_t size = (uint32_t)(height - 1) << 16 | (uint32_t)(width - 1);
    usable = (l0[L_ATTR] & 1) && l0[L_ADDR] == (uint32_t)(uint64_t)framebuffer && l0[L_SIZE] == size &&
             (BLD[BLD_ROUTE] & 0xff) == 0x01 && !(BLD[BLD_CTL] & 0x200);
    if (usable) {
        /* the second channel on pipe 1, over the whole screen, its layer on the left edge showing nothing yet */
        dcache_clean_invalidate_range(clear, sizeof clear);
        volatile uint32_t *l1 = BAR_LAYER;
        l1[L_ADDR] = (uint32_t)(uint64_t)clear;
        l1[L_SIZE] = (uint32_t)(REG_ROWS - 1) << 16 | (uint32_t)(REG_COLS - 1);
        l1[L_COORD] = (uint32_t)REG_TOP << 16;
        l1[L_PITCH] = REG_COLS * 4;
        l1[L_ATTR] = ATTR_ON;
        l1[CH_SIZE] = size;
        BLD[BLD_SIZE1] = size;
        BLD[BLD_COORD1] = 0;
        BLD[BLD_ROUTE] = (BLD[BLD_ROUTE] & ~0xf0u) | 0x20;
        BLD[BLD_PREMUL] |= 2;
        BLD[BLD_CTL] |= 0x200;
    }
    fb = framebuffer;
    fb_w = width;
    freq = timer_freq;
    set_level(DEFAULT_LEVEL);
    fill = (float)level / LEVELS;
}

static float bar_top(void) { return (VOL_UP_ROW + VOL_DOWN_ROW) * 0.5f - BAR_H * 0.5f; }

static void step(int dir, uint64_t now) {
    int n = level + dir;
    if (n >= 0 && n <= LEVELS) {
        set_level(n);
    } else {
        stretch_end = pushing = dir;
    }
    slide_to = 1;
    last_press = now;
}

void volume_keys(unsigned keys, uint64_t now) {
    unsigned pressed = keys & ~prev_keys;
    prev_keys = keys;
    int dir = 0;
    if (pressed & (VOL_UP | VOL_DOWN)) {
        dir = (pressed & VOL_UP) ? 1 : -1;
        repeat_at = now + freq * 2 / 5;              /* held, it repeats after 0.4 s ... */
    } else if ((keys & (VOL_UP | VOL_DOWN)) && now >= repeat_at) {
        dir = (keys & VOL_UP) ? 1 : -1;
        repeat_at = now + freq / 10;                 /* ... ten times a second */
    }
    if (dir) step(dir, now);

    /* held: the edge goes in under the button and stays; let go, it springs back out */
    if (keys & (VOL_UP | VOL_DOWN)) {
        dent_y = (keys & VOL_UP) ? VOL_UP_ROW : VOL_DOWN_ROW;
        dent_to = DENT_HELD;
        slide_to = 1;
        last_press = now;
    } else {
        dent_to = 0;
    }
    /* past an end, it stays stretched while that button is held */
    if (!(keys & (pushing > 0 ? VOL_UP : VOL_DOWN))) pushing = 0;
}

/* x'' = -k x - c x' */
static void spring(float *x, float *v, float k, float c, float dt) {
    *v += (-k * *x - c * *v) * dt;
    *x += *v * dt;
}

static void advance(float dt) {
    const float h = 1.0f / 240;
    for (; dt > 0; dt -= h) {
        float t = dt < h ? dt : h;
        float d = dent - dent_to;                           /* about where it settles: 3 Hz, damping ratio 0.7 */
        spring(&d, &dent_v, 355.0f, 26.4f, t);
        dent = d + dent_to;
        float l = stretch - (pushing ? STRETCH_HELD : 0);    /* 4 Hz, damping ratio 0.7 */
        spring(&l, &stretch_v, 630.0f, 35.1f, t);
        stretch = l + (pushing ? STRETCH_HELD : 0);
        slide += (slide_to - slide) * clampf(t * 14.0f, 0, 1);
        fill += ((float)level / LEVELS - fill) * clampf(t * 20.0f, 0, 1);
    }
    dent = clampf(dent, -9, 9);
    stretch = clampf(stretch, -16, 24);
}

/* e^-x for x >= 0, to about 0.1%: 2^-(x / ln 2), the whole part by the float's exponent and the rest by a quartic */
static float exp_neg(float x) {
    if (x > 80) return 0;
    float t = x * 1.4426950f, f;
    int n = (int)t;
    f = t - n;
    union { float f; uint32_t u; } v;
    v.f = 1 - f * (0.6931472f - f * (0.2402265f - f * (0.0555041f - f * 0.0096181f)));
    v.u -= (uint32_t)n << 23;
    return v.f;
}

/* an opaque colour over a premultiplied pixel, covering a of it */
static uint32_t blend(uint32_t under, uint32_t over, float a) {
    int ia = (int)(a * 256 + 0.5f);
    uint32_t al = ((under >> 24) * (256 - ia) + 255 * ia) >> 8;
    uint32_t r = ((under >> 16 & 255) * (256 - ia) + (over >> 16 & 255) * ia) >> 8;
    uint32_t g = ((under >> 8 & 255) * (256 - ia) + (over >> 8 & 255) * ia) >> 8;
    uint32_t b = ((under & 255) * (256 - ia) + (over & 255) * ia) >> 8;
    return al << 24 | r << 16 | g << 8 | b;
}

/* the frosted glass the track is made of: the app's picture under the bar, blurred and tinted. Columns i0..i1 and
   rows j0..j1 of the region (in its coordinates, the bar and the blur's reach), read from the framebuffer, blurred
   by a box GLASS_R either side across and then down, twice (nearly a Gaussian), and mixed with the tint */
static uint32_t glass[REG_ROWS][GLASS_W];
static int glass_i0, glass_j0;

static void box(int *x, int n, int stride, int *tmp) {
    for (int k = 0; k < n; k++) tmp[k] = x[k * stride];
    for (int k = 0; k < n; k++) {
        int sum = 0;
        for (int d = -GLASS_R; d <= GLASS_R; d++) {
            int m = k + d < 0 ? 0 : k + d >= n ? n - 1 : k + d;   /* the edge pixel repeated */
            sum += tmp[m];
        }
        x[k * stride] = sum / (2 * GLASS_R + 1);
    }
}

static void make_glass(int i0, int i1, int j0, int j1) {
    static int ch[3][REG_ROWS][GLASS_W], tmp[REG_ROWS];
    int w = i1 - i0 + 1, h = j1 - j0 + 1;
    glass_i0 = i0;
    glass_j0 = j0;
    for (int j = 0; j < h; j++) {
        volatile uint32_t *row = fb + (long)(REG_TOP + j0 + j) * fb_w + i0;
        for (int i = 0; i < w; i++) {
            uint32_t p = row[i];
            ch[0][j][i] = p >> 16 & 255, ch[1][j][i] = p >> 8 & 255, ch[2][j][i] = p & 255;
        }
    }
    for (int c = 0; c < 3; c++)
        for (int pass = 0; pass < 2; pass++) {
            for (int j = 0; j < h; j++) box(&ch[c][j][0], w, 1, tmp);
            for (int i = 0; i < w; i++) box(&ch[c][0][i], h, GLASS_W, tmp);
        }
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            uint32_t r = (uint32_t)(ch[0][j][i] * GLASS_MIX + (int)(TRACK_COLOUR >> 16 & 255) * (256 - GLASS_MIX)) >> 8;
            uint32_t g = (uint32_t)(ch[1][j][i] * GLASS_MIX + (int)(TRACK_COLOUR >> 8 & 255) * (256 - GLASS_MIX)) >> 8;
            uint32_t b = (uint32_t)(ch[2][j][i] * GLASS_MIX + (int)(TRACK_COLOUR & 255) * (256 - GLASS_MIX)) >> 8;
            glass[j][i] = 0xff000000u | r << 16 | g << 8 | b;
        }
}

static void layer_off(void) {
    BAR_LAYER[L_ADDR] = (uint32_t)(uint64_t)clear;
    shown = 0;
}

void volume_draw(uint64_t now) {
    float dt = last_t ? (float)(now - last_t) / freq : 0;
    last_t = now;
    if (dt > 0.1f) dt = 0.1f;
    if (now - last_press > freq * 3 / 2) slide_to = 0;
    advance(dt);
    if (!usable || (!shown && slide_to == 0)) return;

    /* gone: the layer clear */
    if (slide_to == 0 && slide < 0.003f && dent < 0.05f && dent > -0.05f && dent_v < 1 && dent_v > -1) {
        layer_off();
        slide = 0;
        dent = dent_v = stretch = stretch_v = 0;
        return;
    }

    /* where the bar is: it slides in from past the edge; stretched, it is thinner about its middle, as if pulled */
    float s = slide * slide * (3 - 2 * slide);
    float x0 = BAR_X - (1 - s) * (BAR_X + BAR_W + 8) + dent;   /* and pushed along by the dent, straight */
    float w = BAR_W - (stretch > 0 ? stretch : 0) * 0.12f, r = w * 0.5f, cx = x0 + BAR_W * 0.5f;
    /* the end pushed past goes out by the stretch, and the other end follows it a little, as if the whole bar were
       pulled that way */
    float pull = stretch * (stretch_end > 0 ? -1.0f : 1.0f);
    float top = bar_top() + (stretch_end > 0 ? pull : pull * FOLLOW);
    float bottom = bar_top() + BAR_H + (stretch_end < 0 ? pull : pull * FOLLOW);
    float fill_y = bottom - fill * (bottom - top);

    /* the glass under it, the blur reaching a pixel past its reach */
    int gr = 2 * GLASS_R + 1;
    int i0 = (int)(cx - BAR_W * 0.5f) - 1, i1 = (int)(cx + BAR_W * 0.5f) + 1;
    int j0 = (int)top - REG_TOP - 1, j1 = (int)bottom - REG_TOP + 1;
    i0 = i0 - gr < 0 ? 0 : i0 - gr;
    i1 = i1 + gr > REG_COLS - 1 ? REG_COLS - 1 : i1 + gr;
    if (i1 - i0 + 1 > GLASS_W) i1 = i0 + GLASS_W - 1;
    j0 = j0 - gr < 0 ? 0 : j0 - gr;
    j1 = j1 + gr > REG_ROWS - 1 ? REG_ROWS - 1 : j1 + gr;
    if (i1 >= i0) make_glass(i0, i1, j0, j1);

    for (int j = 0; j < REG_ROWS; j++) {
        float yc = REG_TOP + j + 0.5f;

        /* this row's left and right edges: the caps round the ends */
        float left = 0, right = 0;
        if (yc > top && yc < bottom) {
            float d = yc - top < bottom - yc ? yc - top : bottom - yc;
            float half = d < r ? __builtin_sqrtf(r * r - (r - d) * (r - d)) : r;
            left = cx - half;
            right = cx + half;
        }
        /* the fill's share of this row, smoothed over its top pixel */
        float f = clampf(yc + 0.5f - fill_y, 0, 1);

        /* the dent's depth at this row: a super-Gaussian, exp(-u^4), round on top like the pad of a finger and
           melting into the edge either side */
        float u = (yc - dent_y) / DENT_REACH, au = u < 0 ? -u : u;
        float u2 = au * au, e = au < 2.2f ? dent * exp_neg(u2 * u2) : 0;
        uint32_t *row = hud[back][j];
        for (int i = 0; i < REG_COLS; i++) {
            uint32_t v = 0;                                              /* clear */
            if (e > i) v = blend(v, DENT_COLOUR, clampf(e - i, 0, 1));   /* the dent, from the edge in to e */
            /* the shadow: by the distance from the bar, fading out over SHADOW */
            if (s > 0) {
                float px = i + 0.5f - cx, cy = yc < top + r ? top + r : yc > bottom - r ? bottom - r : yc;
                float py = yc - cy, dist = __builtin_sqrtf(px * px + py * py) - r;
                if (dist < SHADOW) {
                    float q = 1 - clampf(dist / SHADOW, 0, 1);
                    v = blend(v, DENT_COLOUR, SHADOW_ALPHA * s * q * q);
                }
            }
            /* a grey track, so it shows on black; the fill white inside */
            float cov = clampf((i + 1 < right ? i + 1 : right) - (i > left ? i : left), 0, 1);
            if (cov > 0) {
                v = blend(v, glass[j - glass_j0][i - glass_i0], 0.95f * cov);
                if (f > 0) v = blend(v, FILL_COLOUR, cov * f);
            }
            row[i] = v;
        }
    }

    /* show what was drawn, from the start of the next frame, and draw the other next time */
    dcache_clean_invalidate_range(hud[back], sizeof hud[back]);
    BAR_LAYER[L_ADDR] = (uint32_t)(uint64_t)hud[back];
    shown = 1;
    back ^= 1;
}
