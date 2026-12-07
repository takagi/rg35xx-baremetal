/* The path tracer's integrator: a path from the camera through the scene (radiance), the light reached through
   mirror and glass (specular_at), and the camera and the accumulation of samples. The scenes are in pt_scene.c, the
   glass model in pt_mesh.c, the photon map in pt_photon.c. */
#include "pt_internal.h"

#ifndef PT_MAX_DEPTH
#define PT_MAX_DEPTH 8        /* diffuse bounces a path may take */
#endif

/* Indices of refraction: n at 550 nm, and at other wavelengths l by Cauchy's n(l) = A + B / l^2, that is
   n + B (1/l^2 - 1/0.55^2) with l in micrometres, B from the spread between the F and C lines (486 and 656 nm),
   n_F - n_C = B (1/0.486^2 - 1/0.656^2) = 1.910 B:
   - glass: n = 1.5, and n_F - n_C = 0.0078, an Abbe number (n_d - 1) / (n_F - n_C) of 64, as window glass or BK7;
   - diamond: n = 2.42, and n_F - n_C = 0.025, an Abbe number of 55.
   PT_DISPERSION scales B, to see it better; 0 none, no wavelength picked and every path white. */
#ifndef PT_DISPERSION
#define PT_DISPERSION 1.0f
#endif
#define GLASS_IOR 1.5f
#define GLASS_B (0.0078f / 1.910f)
#define DIAMOND_IOR 2.42f
#define DIAMOND_B (0.025f / 1.910f)

/* Only diamond disperses. Glass's colours spread too little to see under these lights, even at 20 times real, and a
   path through it carrying one colour would only take longer to lose its noise. For glass to disperse too:
   CLEAR(mat) rather than mat == DIAMOND. */
int disperses(int mat) { return mat == DIAMOND && PT_DISPERSION != 0.0f; }

static float ior_of(int mat, float lam) {
    float n = mat == DIAMOND ? DIAMOND_IOR : GLASS_IOR, b = mat == DIAMOND ? DIAMOND_B : GLASS_B;
    if (lam == 0 || !disperses(mat)) return n;
    return n + PT_DISPERSION * b * (1.0f / (lam * lam) - 1.0f / (0.55f * 0.55f));
}

/* a wavelength from 380 to 720 nm (spectrum.h, from make_spectrum.py), picked in proportion to its r + g + b: a bin
   by the running sum, then a place in it, the colour linear between the bin's two ends */
#include "spectrum.h"
float pick_wavelength(unsigned int *rng, vec *w) {
    float u = rnd(rng);
    int k = 0;
    while (k < SPECTRUM_N - 2 && u >= spectrum_cdf[k]) k++;
    float lo = k ? spectrum_cdf[k - 1] : 0.0f, f = (u - lo) / (spectrum_cdf[k] - lo);
    if (f < 0) f = 0;
    if (f > 1) f = 1;
    const float *a = spectrum_rgb[k], *b = spectrum_rgb[k + 1];
    *w = mul(v3(a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f, a[2] + (b[2] - a[2]) * f), spectrum_scale[k]);
    return (SPECTRUM_LO + SPECTRUM_STEP * ((float)k + f)) * 0.001f;
}

/* what a ray d does at glass hit h: the reflected direction, the refracted one, and the share of light reflected, by
   Fresnel (Schlick's approximation), or 1 by total internal reflection; with wavelength lam's index */
static float glass_split(vec d, const struct hit *h, float lam, vec *refl, vec *refr) {
    vec n = h->ns;
    float ior = ior_of(h->mat, lam), eta = 1.0f / ior;
    if (dot(d, h->n) > 0) {   /* leaving the glass */
        n = mul(n, -1.0f);
        eta = ior;
    }
    float cosi = -dot(d, n);
    if (cosi <= 0) {   /* a smoothed normal leaning so far that the ray seems to come from behind it: the facet's */
        n = eta > 1.0f ? mul(h->n, -1.0f) : h->n;
        cosi = -dot(d, n);
    }
    *refl = reflect(d, n);
    float k = 1.0f - eta * eta * (1.0f - cosi * cosi);
    if (k <= 0) return 1.0f;
    float cost = __builtin_sqrtf(k);
    *refr = add(mul(d, eta), mul(n, eta * cosi - cost));
    /* Schlick takes the angle on the air side */
    float c = eta > 1.0f ? cost : cosi, r0 = (1.0f - ior) / (1.0f + ior);
    r0 *= r0;
    float m = 1.0f - c;
    return r0 + (1.0f - r0) * m * m * m * m * m;
}

/* the direction a ray takes at glass: reflected or refracted, picked at random by the share reflected */
vec glass_dir(vec d, const struct hit *h, float lam, unsigned int *rng) {
    vec refl, refr;
    float fr = glass_split(d, h, lam, &refl, &refr);
    return rnd(rng) < fr ? refl : refr;
}

/* cosine-weighted direction around n, via a uniform point in the unit disk (no trig needed) */
static vec cosine_dir(vec n, unsigned int *rng) {
    float x, y, r2;
    do {
        x = 2.0f * rnd(rng) - 1.0f;
        y = 2.0f * rnd(rng) - 1.0f;
        r2 = x * x + y * y;
    } while (r2 >= 1.0f);
    float z = __builtin_sqrtf(1.0f - r2);
    vec a = (n.x > 0.9f || n.x < -0.9f) ? v3(0, 1, 0) : v3(1, 0, 0);
    vec t = norm(cross(a, n));
    vec bt = cross(n, t);
    return add(add(mul(t, x), mul(bt, y)), mul(n, z));
}

#define INV_PI 0.31830988f

/* The light reached through mirror and glass alone, from a ray d that hits mirror or glass at p (h, the path's
   depth-th mirror or glass hit, counted against PT_MAX_SPECULAR), with weight w: at glass both ways, reflected and refracted, each times its share, rather than
   one picked at random. Picking at random, the light reflected off the outside of the glass (a share of a few per
   cent) or after reflections inside it shows in one sample in 25 or fewer, at full brightness, as highlights that
   stay noisy. Branches whose weight falls below 0.01 go on by Russian roulette, so a ray makes a few branches at
   most. lam: the wavelength followed (the caller multiplies by its colour), or 0, none yet. */
static vec specular_light(vec o, vec d, int depth, float w, float lam, unsigned int *rng);

static vec specular_branch(vec p, vec n, vec d, int depth, float w, float lam, unsigned int *rng) {
    if (w < 0.01f) {
        if (rnd(rng) * 0.01f >= w) return v3(0, 0, 0);
        w = 0.01f;
    }
    return specular_light(add(p, mul(n, dot(d, n) > 0 ? 1e-4f : -1e-4f)), d, depth, w, lam, rng);
}

static vec specular_at(vec p, struct hit h, vec d, int depth, float w, float lam, unsigned int *rng) {
    if (h.mat == MIRROR) return specular_branch(p, h.n, reflect(d, h.n), depth + 1, w, lam, rng);
    vec refl, refr;
    float fr = glass_split(d, &h, lam, &refl, &refr);
    vec s = specular_branch(p, h.n, refl, depth + 1, w * fr, lam, rng);
    if (fr < 1.0f) s = add(s, specular_branch(p, h.n, refr, depth + 1, w * (1.0f - fr), lam, rng));
    return s;
}

static vec specular_light(vec o, vec d, int depth, float w, float lam, unsigned int *rng) {
    struct hit h;
    if (depth >= PT_MAX_SPECULAR || !trace(o, d, 1e9f, &h)) return v3(0, 0, 0);
    if (IS_LIGHT(h.mat)) return mul(emission_of(h.mat), w);
    if (h.mat != MIRROR && !CLEAR(h.mat)) return v3(0, 0, 0);
    vec p = add(o, mul(d, h.t));
    if (lam == 0 && disperses(h.mat)) {   /* the first diamond on the way: one wavelength from here */
        vec c;
        lam = pick_wavelength(rng, &c);
        return mulv(specular_at(p, h, d, depth, w, lam, rng), c);
    }
    return specular_at(p, h, d, depth, w, lam, rng);
}

static vec radiance(vec o, vec d, unsigned int *rng) {
    vec sum = v3(0, 0, 0), thr = v3(1, 1, 1);
    /* whether the light, if this ray reaches it, still has to be counted: only for the camera ray itself; after a
       diffuse surface the explicit light sampling below counts it, after mirror or glass specular_at */
    int count_light = 1, use_photons = photons_on(), met_diffuse = 0;
    int spec_done = 0;   /* this run of mirror and glass hits has had its specular_at */
    int spec = 0;        /* mirror and glass hits so far, which do not count against PT_MAX_DEPTH */
    float lam = 0;       /* the wavelength followed since the path entered a diamond, if any */
    for (int depth = 0; depth < PT_MAX_DEPTH;) {
        struct hit h;
        if (!trace(o, d, 1e9f, &h)) break;
        if (IS_LIGHT(h.mat)) {
            if (count_light) sum = add(sum, mulv(thr, emission_of(h.mat)));
            break;
        }
        vec p = add(o, mul(d, h.t));
        if (h.mat == MIRROR || CLEAR(h.mat)) {
            if (lam == 0 && disperses(h.mat)) {
                vec c;
                lam = pick_wavelength(rng, &c);
                thr = mulv(thr, c);
            }
            /* light through mirror and glass, unless the photon map counts it: added once for the whole run of
               mirror and glass hits, every way it splits, so the path below no longer counts it */
            if (!spec_done && !(use_photons && met_diffuse)) {
                sum = add(sum, mulv(thr, specular_at(p, h, d, spec, 1.0f, lam, rng)));
                spec_done = 1;
            }
            d = h.mat == MIRROR ? reflect(d, h.n) : glass_dir(d, &h, lam, rng);
            /* start just off the surface, on the side the new ray goes */
            o = add(p, mul(h.n, dot(d, h.n) > 0 ? 1e-4f : -1e-4f));
            count_light = 0;
            if (++spec >= PT_MAX_SPECULAR) break;
            continue;
        }
        count_light = 0;
        spec_done = 0;
        met_diffuse = 1;
        vec n = dot(h.n, d) > 0 ? mul(h.n, -1.0f) : h.n;
        vec alb = room->albedo[h.mat];
        vec po = add(p, mul(n, 1e-4f));

        /* caustic light, from the photon map: diffuse, so albedo / pi of it */
        if (use_photons) sum = add(sum, mul(mulv(mulv(thr, alb), caustic(p, n)), INV_PI));

        /* direct light: one sample on one of the lights */
        float pick;
        const struct rect *l = pick_light(rng, &pick);
        vec q = v3(l->a0 + (l->a1 - l->a0) * rnd(rng), l->pos, l->b0 + (l->b1 - l->b0) * rnd(rng));
        vec wl = sub(q, po);
        float dist2 = dot(wl, wl), dist = __builtin_sqrtf(dist2);
        wl = mul(wl, 1.0f / dist);
        float cs = dot(n, wl), cl = wl.y;  /* the light faces straight down */
        if (cs > 0 && cl > 0) {
            if (!occluded(po, wl, dist - 1e-3f)) {
                float g = cs * cl * LIGHT_AREA(l) / dist2 * INV_PI;
                if (room->nlights > 1) g *= pick;
                sum = add(sum, mul(mulv(mulv(thr, alb), room->emission), g));
            }
        }

        /* indirect: cosine sampling cancels the cos/pi of a diffuse surface, leaving the albedo */
        thr = mulv(thr, alb);
        if (depth >= 2) {
            float pmax = thr.x > thr.y ? (thr.x > thr.z ? thr.x : thr.z) : (thr.y > thr.z ? thr.y : thr.z);
            if (rnd(rng) >= pmax) break;
            thr = mul(thr, 1.0f / pmax);
        }
        o = po;
        d = cosine_dir(n, rng);
        depth++;
    }
    return sum;
}

/* ---------- camera and accumulation ---------- */

static float accum[PT_W * PT_H * 3];
static unsigned int row_samples[PT_H];
unsigned int rngs[PT_MAX_PARTS];
/* during the first pass, which goes pixel by pixel rather than row by row: the pixels that have their sample are
   those whose seen[] is the picture's number, gen, so a new picture needs no clearing */
static unsigned char seen[PT_W * PT_H];
static unsigned char gen;
static int first_done;

/* the camera: position, and right, up and forward directions; the default looks straight into the open side */
static vec cam = {0.5f, 0.5f, -1.35f}, cam_r = {1, 0, 0}, cam_u = {0, 1, 0}, cam_f = {0, 0, 1};

void pt_set_camera(float yaw, float pitch, float dist) {
    float cp = cos_(pitch);
    cam = add(room->target, mul(v3(sin_(yaw) * cp, -sin_(pitch), -cos_(yaw) * cp), dist));
    cam_f = norm(sub(room->target, cam));
    cam_r = norm(cross(v3(0, 1, 0), cam_f));
    cam_u = cross(cam_f, cam_r);
}

void pt_restart(void) {
    /* the next picture number, clearing seen[] only when the number comes round again */
    if (++gen == 0) {
        for (int k = 0; k < PT_W * PT_H; k++)
            seen[k] = 0;
        gen = 1;
    }
    for (int y = 0; y < PT_H; y++)
        row_samples[y] = 0;
    first_done = 0;
    /* the photons do not depend on the camera: keep the map there is, as the new picture's first */
    photons_restart();
}

void pt_init(void) {
    gen = 0xFF;   /* so the restart below clears seen[] */
    photons_clear();
    pt_restart();
    for (int k = 0; k < PT_MAX_PARTS; k++)
        rngs[k] = 0x9E3779B9u * (unsigned int)(k + 1);
}

/* a sample for pixel (x, y): the first, or one more */
static void trace_pixel(int x, int y, unsigned int *rng, int first) {
    const float aspect = (float)PT_W / PT_H;
    float sx = (2.0f * (x + rnd(rng)) / PT_W - 1.0f) * aspect * room->tan_half_fov;
    float sy = (1.0f - 2.0f * (y + rnd(rng)) / PT_H) * room->tan_half_fov;
    vec c = radiance(cam, norm(add(add(mul(cam_r, sx), mul(cam_u, sy)), cam_f)), rng);
    float *a = &accum[(y * PT_W + x) * 3];
    if (first) {
        a[0] = c.x;
        a[1] = c.y;
        a[2] = c.z;
    } else {
        a[0] += c.x;
        a[1] += c.y;
        a[2] += c.z;
    }
}

void pt_trace_points(int y, int x0, int xstride, int part) {
    for (int x = x0; x < PT_W; x += xstride) {
        trace_pixel(x, y, &rngs[part], 1);
        seen[y * PT_W + x] = gen;
    }
}

void pt_first_pass_done(void) {
    for (int y = 0; y < PT_H; y++)
        row_samples[y] = 1;
    first_done = 1;
}

void pt_trace_rows(int first, int stride, int count, int part, int nparts) {
    for (int k = part; k < count; k += nparts) {
        int y = first + k * stride;
        for (int x = 0; x < PT_W; x++)
            trace_pixel(x, y, &rngs[part], 0);
        row_samples[y]++;
    }
}

/* full passes: the fewest samples any row has */
unsigned int pt_samples(void) {
    unsigned int n = row_samples[0];
    for (int y = 1; y < PT_H; y++)
        if (row_samples[y] < n) n = row_samples[y];
    return n;
}

static unsigned int to_byte(float v) {
    if (v <= 0.0f) return 0;
    v = __builtin_sqrtf(v);  /* gamma 2 */
    return v >= 1.0f ? 255 : (unsigned int)(v * 255.0f);
}

#define PT_SCALE (PT_OUT_W / PT_W)

static unsigned int to_rgb(const float *a, float inv) {
    return 0xFF000000u | (to_byte(a[0] * inv) << 16) | (to_byte(a[1] * inv) << 8) | to_byte(a[2] * inv);
}

void pt_render_row(int y, unsigned int *out) {
    int src = y / PT_SCALE;
    if (!first_done) {
        /* a pixel without its sample yet shows the traced pixel at the corner of the smallest square around it,
           of side 2, 4, ... up to PT_FIRST_BLOCK, that has one: a mosaic that refines as the levels go by */
        for (int x = 0; x < PT_W; x++) {
            unsigned int c = 0xFF000000u;
            for (int b = 1; b <= PT_FIRST_BLOCK; b *= 2) {
                int p = (src & ~(b - 1)) * PT_W + (x & ~(b - 1));
                if (seen[p] == gen) {
                    c = to_rgb(&accum[p * 3], 1.0f);
                    break;
                }
            }
            for (int s = 0; s < PT_SCALE; s++) out[PT_SCALE * x + s] = c;
        }
        return;
    }
    /* per row, since a pass in progress has given the rows above it one sample more */
    unsigned int n = row_samples[src];
    float inv = n ? 1.0f / n : 0.0f;
    const float *a = &accum[src * PT_W * 3];
    for (int x = 0; x < PT_W; x++) {
        unsigned int c = to_rgb(a, inv);
        for (int s = 0; s < PT_SCALE; s++) out[PT_SCALE * x + s] = c;
        a += 3;
    }
}
