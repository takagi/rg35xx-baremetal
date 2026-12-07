#ifndef PT_INTERNAL_H
#define PT_INTERNAL_H

/* What the path tracer's parts share: pt_scene.c (rooms, objects, the scene table, trace and occluded), pt_mesh.c
   (triangle meshes and their BVH), pt_photon.c (the photon map) and pt.c (the integrator, the camera and the
   accumulation). */

#include "pt.h"
#include "trig.h"

#ifndef PT_MAX_SPECULAR
#define PT_MAX_SPECULAR 24    /* mirror and glass hits a path may take besides: light can bounce inside a diamond many
                                 times before it gets out */
#endif

typedef struct { float x, y, z; } vec;

static inline vec v3(float x, float y, float z) { vec r = {x, y, z}; return r; }
static inline vec add(vec a, vec b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline vec sub(vec a, vec b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline vec mul(vec a, float s) { return v3(a.x * s, a.y * s, a.z * s); }
static inline vec mulv(vec a, vec b) { return v3(a.x * b.x, a.y * b.y, a.z * b.z); }
static inline float dot(vec a, vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline vec cross(vec a, vec b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static inline vec norm(vec a) { return mul(a, 1.0f / __builtin_sqrtf(dot(a, a))); }
static inline float comp(vec v, int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }
static inline vec reflect(vec d, vec n) { return sub(d, mul(n, 2.0f * dot(d, n))); }

/* xorshift; each part has its own state so cores tracing at the same time don't share one */
static inline float rnd(unsigned int *rng) {
    *rng ^= *rng << 13;
    *rng ^= *rng >> 17;
    *rng ^= *rng << 5;
    return (*rng >> 8) * (1.0f / 16777216.0f);
}
extern unsigned int rngs[PT_MAX_PARTS];   /* part k's, in pt.c */

/* the diffuse materials first, as they index the room's albedo[]: white, the left wall's colour, the right's; the
   lights last, light k of a room being LIGHT + k */
enum { WHITE, RED, GREEN, MIRROR, GLASS, DIAMOND, LIGHT };
#define IS_LIGHT(m) ((m) >= LIGHT)
#define CLEAR(m) ((m) == GLASS || (m) == DIAMOND)   /* light goes through: glass or diamond */

/* ---------- the room: open at z = 0, where the camera looks in ---------- */

/* axis-aligned rectangle: plane coord[axis] == pos, bounded on the other two axes */
struct rect { int axis; float pos, a0, a1, b0, b1; int mat; };

/* the walls, the lights and the lens of a scene */
#define MAX_RECTS 10
#define MAX_LIGHTS 5
struct room {
    struct rect rects[MAX_RECTS];   /* floor, ceiling, back, left, right, then the lights, facing down */
    vec albedo[3];
    vec emission;                   /* of the lights, light k's times gain[k] */
    float gain[MAX_LIGHTS];
    vec target;                     /* what the camera orbits */
    float tan_half_fov;             /* half the vertical field of view */
    float pitch, dist;              /* the first view, with yaw 0 (pt_default_view) */
    float pitch_lo, pitch_hi;       /* how far the D-pad may tilt the view */
    int nrects, nlights;            /* the lights are the last nlights of the rects */
};

extern const struct room *room;   /* the scene's */
/* light k of the room's nlights, and what a light material gives off */
#define LIGHT_RECT(k) (&room->rects[room->nrects - room->nlights + (k)])
#define LIGHT_AREA(l) (((l)->a1 - (l)->a0) * ((l)->b1 - (l)->b0))
static inline vec emission_of(int mat) { return mul(room->emission, room->gain[mat - LIGHT]); }

/* one of the room's lights, picked in proportion to the power it gives off (area x gain); *scale is what a sample of
   it is worth, its gain over the chance of picking it. With one light no random number is used. */
const struct rect *pick_light(unsigned int *rng, float *scale);

/* ---------- what rays hit ---------- */

struct sphere { vec center; float r; int mat; };

/* n: the surface's own normal, which tells the two sides apart; ns: the normal light bends and reflects about, the
   same but on a mesh, where it is smoothed across each triangle */
struct hit { float t; vec n, ns; int mat; };

/* the nearest hit in the scene before tmax */
int trace(vec o, vec d, float tmax, struct hit *best);
/* whether anything but the light lies on the way from o along d before tmax: trace() without looking for the
   nearest, which on the mesh can stop at the first triangle */
int occluded(vec o, vec d, float tmax);

/* the scene's photon targets: the spheres round its mirror and glass, at most 2; none, no photon map */
int photon_targets(const struct sphere **targets);

/* pt_mesh.c: the glass model's nearest hit before tmax; or, with any set, whether there is one at all (h untouched),
   for shadows */
int hit_mesh(vec o, vec d, float tmax, struct hit *h, int any);
extern struct sphere glass_bound;   /* round the model: where photons are aimed */

/* pt.c: dispersion, diamond bending blue more than red (glass does not: disperses() says why). A path (or a photon)
   that meets a material that disperses follows one wavelength from there on, refracting with that wavelength's index,
   and carries that wavelength's colour rather than white. pick_wavelength gives the wavelength, in micrometres, and in
   *w the colour to carry, which averages white over many picks. lam 0: none picked yet. */
int disperses(int mat);
float pick_wavelength(unsigned int *rng, vec *w);

/* pt.c: the direction a ray takes at glass: reflected or refracted, picked at random by the share reflected, with
   wavelength lam's index */
vec glass_dir(vec d, const struct hit *h, float lam, unsigned int *rng);

/* pt_photon.c: whether the current picture has a photon map; the caustic light it gives on p, on a surface facing
   n; and, for pt_init and pt_restart, forgetting the maps or keeping only the last as the new picture's first */
int photons_on(void);
vec caustic(vec p, vec n);
void photons_clear(void);
void photons_restart(void);

#endif
