/* Caustic photons: progressive photon mapping (Knaus and Zwicker 2011).
   Light that reaches a diffuse surface through mirror or glass (a caustic) is what the path tracer finds only by
   chance, as bright specks. Instead, before each pass, photons are shot from the light towards the glass (the
   scene's photon targets: the sphere, or a sphere round the model), and those that land on a diffuse surface after
   them are kept in a grid; every diffuse hit of the pass then adds the caustic light of the photons within a radius r
   around it, and paths no longer count the light reached through mirror or glass once they have met a diffuse
   surface. Each pass has its own photons and a slightly smaller r, r_{i+1}^2 = r_i^2 (i + alpha) / (i + 1), so the
   average over passes converges to the right picture. */
#include "pt_internal.h"

#ifndef PT_PHOTONS
#define PT_PHOTONS 20000        /* shot per photon map, that is per pass */
#endif
#define PHOTON_R1 0.02f         /* the first map's radius; also the grid's cell size, which no later r exceeds */
#define PHOTON_ALPHA 0.6667f
#define PHOTON_HASH (1 << 16)   /* grid cells hashed into this many buckets */

struct photon { vec p, power, dir; };   /* dir: the way it was going, so it lights only that side */
static struct photon shot[PT_PHOTONS];          /* while shooting: each part's photons in a slice of its own */
static int shot_count[PT_MAX_PARTS], shot_per_part, shot_parts;
static struct photon photons[PT_PHOTONS];       /* the map: photons sorted by bucket */
static unsigned int bucket_start[PHOTON_HASH + 1];
static int photon_maps;                         /* maps the current picture has used; 0: none yet */
static float photon_r2;

int pt_wants_photons(void) {
    const struct sphere *targets[2];
    return photon_targets(targets) > 0;
}

int photons_on(void) { return pt_wants_photons() && photon_maps > 0; }

void photons_clear(void) { photon_maps = 0; }

void photons_restart(void) {
    if (photon_maps) {
        photon_maps = 1;
        photon_r2 = PHOTON_R1 * PHOTON_R1;
    }
}

static int cell(float v) { return (int)((v + 1.0f) * (1.0f / PHOTON_R1)); }   /* + 1: never negative */

static unsigned int bucket(int ix, int iy, int iz) {
    return ((unsigned int)ix * 73856093u ^ (unsigned int)iy * 19349663u ^ (unsigned int)iz * 83492791u)
           & (PHOTON_HASH - 1);
}

/* the caustic light falling on p, on a surface facing n: the photons' power within the radius, per area */
vec caustic(vec p, vec n) {
    /* r is at most a cell, so the 2 x 2 x 2 cells nearest p cover the disc */
    int c[3], lo[3];
    float v[3] = {p.x, p.y, p.z};
    for (int k = 0; k < 3; k++) {
        c[k] = cell(v[k]);
        float f = (v[k] + 1.0f) * (1.0f / PHOTON_R1) - (float)c[k];
        lo[k] = f < 0.5f ? c[k] - 1 : c[k];
    }
    unsigned int seen_b[8];
    int nb = 0;
    vec sum = v3(0, 0, 0);
    for (int k = 0; k < 8; k++) {
        unsigned int b = bucket(lo[0] + (k & 1), lo[1] + (k >> 1 & 1), lo[2] + (k >> 2));
        int dup = 0;   /* two cells may share a bucket; count its photons once */
        for (int j = 0; j < nb; j++) dup |= seen_b[j] == b;
        if (dup) continue;
        seen_b[nb++] = b;
        for (unsigned int i = bucket_start[b]; i < bucket_start[b + 1]; i++) {
            vec d = sub(photons[i].p, p);
            float dn = dot(d, n);
            /* on the same plane, the room's diffuse surfaces being all flat, and landed on the side n faces: the
               surfaces are single sheets, and the floor seen from below must not show the caustic on its top; this
               also keeps a photon on one face of the short box, by an edge, off the face round the corner */
            if (dot(d, d) < photon_r2 && dn > -1e-3f && dn < 1e-3f && dot(photons[i].dir, n) < 0)
                sum = add(sum, photons[i].power);
        }
    }
    return mul(sum, 1.0f / (3.14159265f * photon_r2));
}

void pt_shoot_photons(int part, int nparts) {
    unsigned int *rng = &rngs[part];
    const struct sphere *targets[2];
    int ntargets = photon_targets(targets);
    int nl = room->nlights;
    int per = ntargets ? PT_PHOTONS / nparts : 0, n = 0;   /* no targets: none */
    struct photon *out = &shot[part * per];
    for (int k = 0; k < per; k++) {
        /* a point on the light, a target picked at random, and a direction uniformly within the cone from the point
           that holds the target */
        float pick;
        const struct rect *l = pick_light(rng, &pick);
        vec x0 = v3(l->a0 + (l->a1 - l->a0) * rnd(rng), l->pos - 1e-4f, l->b0 + (l->b1 - l->b0) * rnd(rng));
        int picked = ntargets > 1 && rnd(rng) < 0.5f;
        const struct sphere *s = targets[picked];
        vec axis = sub(s->center, x0);
        float dist2 = dot(axis, axis);
        axis = mul(axis, 1.0f / __builtin_sqrtf(dist2));
        float cmax = __builtin_sqrtf(1.0f - s->r * s->r / dist2);
        float ct = 1.0f - rnd(rng) * (1.0f - cmax), st = __builtin_sqrtf(1.0f - ct * ct);
        float phi = 6.2831853f * rnd(rng);
        vec a = (axis.x > 0.9f || axis.x < -0.9f) ? v3(0, 1, 0) : v3(1, 0, 0);
        vec t = norm(cross(a, axis)), b = cross(axis, t);
        vec d = add(add(mul(t, st * cos_(phi)), mul(b, st * sin_(phi))), mul(axis, ct));
        float cl = -d.y;   /* the light faces straight down */
        if (cl <= 0) continue;
        /* 1 / the pdf of the direction: with one target, the cone's solid angle; with two, picked half the time each,
           the direction could have come from either cone, so the pdf is the sum over the cones that hold it. The cone
           it was drawn from always counts: at its edge the test can fail by rounding, and with no cone the pdf was 0
           and the photon's power infinite, a pixel by it white for good (Jensen's box, about one photon in 2 million) */
        float inv_pdf = 0;
        if (ntargets > 1) {
            float pdf = 0;
            for (int j = 0; j < ntargets; j++) {
                vec aj = sub(targets[j]->center, x0);
                float d2 = dot(aj, aj), cj = __builtin_sqrtf(1.0f - targets[j]->r * targets[j]->r / d2);
                if (j == picked || dot(d, aj) >= cj * __builtin_sqrtf(d2)) pdf += 0.5f / (6.2831853f * (1.0f - cj));
            }
            inv_pdf = 1.0f / pdf;
        }
        /* power: radiance x cos / (pdf of the point x pdf of the direction x photons shot) */
        float e = ntargets > 1 ? cl * LIGHT_AREA(l) * inv_pdf : cl * LIGHT_AREA(l) * 6.2831853f * (1.0f - cmax);
        if (nl > 1) e *= pick;
        vec power = mul(room->emission, e / (float)(per * nparts));
        /* only light that goes through the sphere: anything else in the way is direct light, sampled already */
        struct hit h;
        if (!trace(x0, d, 1e9f, &h) || (!CLEAR(h.mat) && h.mat != MIRROR)) continue;
        vec o = x0;
        float lam = 0;   /* the wavelength it carries since it entered a diamond, if any */
        for (int depth = 0; depth < PT_MAX_SPECULAR; depth++) {
            vec p = add(o, mul(d, h.t));
            if (h.mat == MIRROR || CLEAR(h.mat)) {
                if (lam == 0 && disperses(h.mat)) {
                    vec w;
                    lam = pick_wavelength(rng, &w);
                    power = mulv(power, w);
                }
                vec nd = h.mat == MIRROR ? reflect(d, h.n) : glass_dir(d, &h, lam, rng);
                o = add(p, mul(h.n, dot(nd, h.n) > 0 ? 1e-4f : -1e-4f));
                d = nd;
                if (!trace(o, d, 1e9f, &h)) break;
                continue;
            }
            if (!IS_LIGHT(h.mat)) {
                out[n].p = p;
                out[n].power = power;
                out[n].dir = d;
                n++;
            }
            break;
        }
    }
    shot_count[part] = n;
    shot_per_part = per;
    shot_parts = nparts;
}

void pt_build_photon_map(void) {
    /* counting sort by bucket: count, sum up to each bucket's end, then place from the end backwards, which leaves
       bucket_start[b] at bucket b's start */
    for (int b = 0; b <= PHOTON_HASH; b++) bucket_start[b] = 0;
    unsigned int total = 0;
    for (int part = 0; part < shot_parts; part++)
        for (int i = 0; i < shot_count[part]; i++) {
            vec p = shot[part * shot_per_part + i].p;
            bucket_start[bucket(cell(p.x), cell(p.y), cell(p.z))]++;
            total++;
        }
    for (int b = 1; b < PHOTON_HASH; b++) bucket_start[b] += bucket_start[b - 1];
    bucket_start[PHOTON_HASH] = total;
    for (int part = 0; part < shot_parts; part++)
        for (int i = 0; i < shot_count[part]; i++) {
            const struct photon *ph = &shot[part * shot_per_part + i];
            photons[--bucket_start[bucket(cell(ph->p.x), cell(ph->p.y), cell(ph->p.z))]] = *ph;
        }
    /* the next map in the picture's sequence, with its smaller radius */
    if (photon_maps == 0) photon_r2 = PHOTON_R1 * PHOTON_R1;
    else photon_r2 *= ((float)photon_maps + PHOTON_ALPHA) / ((float)photon_maps + 1.0f);
    photon_maps++;
}
