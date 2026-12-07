/* The path tracer's scenes: their rooms, the objects in them (boxes, spheres, the diamond, the glass model of
   pt_mesh.c), and the table that says which scene has which; trace() and occluded() go through the scene's list. */
#include "pt_internal.h"

#ifndef PT_LIGHT
#define PT_LIGHT 40.0f
#endif
#ifndef PT_JENSEN_LIGHT
#define PT_JENSEN_LIGHT 12.0f   /* white; the light is 3.5 times the area of Cornell's */
#endif
#ifndef PT_SPOT_LIGHT
#define PT_SPOT_LIGHT 150.0f    /* each of the jeweller's four spotlights, together a little under Cornell's light */
#endif
#ifndef PT_PANEL_GAIN
#define PT_PANEL_GAIN 0.013f    /* the jeweller's soft panel, against a spotlight: its reflections light grey rather
                                   than white, so the spotlights' points stand out */
#endif

/* ---------- rooms ---------- */

/* Cornell's box: the unit cube */
static const struct room cornell_room = {
    {
        {1, 0.0f, 0, 1, 0, 1, WHITE},   /* floor */
        {1, 1.0f, 0, 1, 0, 1, WHITE},   /* ceiling */
        {2, 1.0f, 0, 1, 0, 1, WHITE},   /* back */
        {0, 0.0f, 0, 1, 0, 1, RED},     /* left */
        {0, 1.0f, 0, 1, 0, 1, GREEN},   /* right */
        {1, 0.999f, 0.39f, 0.61f, 0.40f, 0.60f, LIGHT},
    },
    {{0.725f, 0.71f, 0.68f}, {0.63f, 0.065f, 0.05f}, {0.14f, 0.45f, 0.091f}},
    {PT_LIGHT, PT_LIGHT * 0.75f, PT_LIGHT * 0.45f},
    {1},
    {0.5f, 0.5f, 0.5f},
    0.3640f,   /* vertical fov 40 deg */
    0.0f, 1.85f,
    -0.35f, 0.35f,   /* 20 degrees each way */
    6, 1,
};

/* Henrik Wann Jensen's box with a mirror and a glass sphere ("+ global illumination",
   graphics.ucsd.edu/~henrik/images/cbox.html, 2000), in the dimensions of Kevin Beason's smallpt, which renders the
   same picture: the room 98 wide, 81.6 high and 170 deep, here scaled to a height of 1, so 1.201 x 1 x 2.083, with
   the left wall red and the right blue, as smallpt's (0.75, 0.25, 0.25) and (0.25, 0.25, 0.75), the rest 0.75.
   smallpt's light is the cap of a huge sphere; this one is the rectangle of Jensen's picture, measured off it. */
#define JW 1.2010f   /* 98 / 81.6 */
#define JD 2.0833f   /* 170 / 81.6 */
static const struct room jensen_room = {
    {
        {1, 0.0f, 0, JW, 0, JD, WHITE},   /* floor */
        {1, 1.0f, 0, JW, 0, JD, WHITE},   /* ceiling */
        {2, JD, 0, JW, 0, 1, WHITE},      /* back: x, then y */
        {0, 0.0f, 0, 1, 0, JD, RED},      /* left: y, then z */
        {0, JW, 0, 1, 0, JD, GREEN},      /* right, blue here */
        {1, 0.999f, 0.40f, 0.80f, 0.89f, 1.27f, LIGHT},
    },
    {{0.75f, 0.75f, 0.75f}, {0.75f, 0.25f, 0.25f}, {0.25f, 0.25f, 0.75f}},
    {PT_JENSEN_LIGHT, PT_JENSEN_LIGHT, PT_JENSEN_LIGHT},
    {1},
    /* smallpt's camera, (50, 52, 295.6) looking along (0, -0.042612, -1) with a vertical tan of 0.2568: here
       (0.6005, 0.6373, -1.539), orbiting a point 2.58 along its view */
    {0.6005f, 0.5274f, 1.0390f},
    0.2568f,
    -0.0426f, 2.58f,
    -0.39f, 0.31f,
    6, 1,
};

/* A jeweller's window. Walls and floor of navy velvet, so the facets that look at them go dark; a pedestal of black
   velvet under the stone (WHITE here); in the ceiling a large soft panel, which the stone's brilliance sends back as
   white, and four small bright spotlights, each a point of its own in the facets, jumping from facet to facet as the
   stone turns; the camera close, looking down at the stone. */
#define SPOT 0.05f   /* each spotlight's side */
static const struct room jeweller_room = {
    {
        {1, 0.0f, 0, 1, 0, 1, RED},   /* floor */
        {1, 1.0f, 0, 1, 0, 1, RED},   /* ceiling */
        {2, 1.0f, 0, 1, 0, 1, RED},   /* back */
        {0, 0.0f, 0, 1, 0, 1, RED},   /* left */
        {0, 1.0f, 0, 1, 0, 1, RED},   /* right */
        {1, 0.998f, 0.20f, 0.80f, 0.20f, 0.80f, LIGHT},   /* the soft panel */
        {1, 0.997f, 0.28f, 0.28f + SPOT, 0.22f, 0.22f + SPOT, LIGHT + 1},
        {1, 0.997f, 0.67f, 0.67f + SPOT, 0.22f, 0.22f + SPOT, LIGHT + 2},
        {1, 0.997f, 0.30f, 0.30f + SPOT, 0.62f, 0.62f + SPOT, LIGHT + 3},
        {1, 0.997f, 0.65f, 0.65f + SPOT, 0.62f, 0.62f + SPOT, LIGHT + 4},
    },
    {{0.035f, 0.033f, 0.038f}, {0.020f, 0.024f, 0.055f}, {0, 0, 0}},
    {PT_SPOT_LIGHT, PT_SPOT_LIGHT, PT_SPOT_LIGHT * 0.96f},
    {PT_PANEL_GAIN, 1, 1, 1, 1},
    {0.50f, 0.36f, 0.55f},   /* the stone */
    0.2200f,
    /* 34 degrees down, into the stone's table, close enough that the stone fills most of the width and its facets
       read as facets; from 43 to 14 degrees, so the camera, above the ceiling's height, never looks through it */
    -0.60f, 1.10f,
    -0.75f, -0.25f,
    10, 5,
};

const struct room *room = &cornell_room;

const struct rect *pick_light(unsigned int *rng, float *scale) {
    int nl = room->nlights;
    *scale = 1.0f;
    if (nl == 1) return LIGHT_RECT(0);
    float w[MAX_LIGHTS] = {0}, total = 0;
    for (int k = 0; k < nl; k++) {
        w[k] = LIGHT_AREA(LIGHT_RECT(k)) * room->gain[k];
        total += w[k];
    }
    float r = rnd(rng) * total;
    int k = 0;
    while (k < nl - 1 && r >= w[k]) r -= w[k++];
    *scale = room->gain[k] * total / w[k];
    return LIGHT_RECT(k);
}

/* ---------- objects ---------- */

/* box rotated about the y axis; c/s are cos/sin of the rotation */
struct box { vec center, half; float c, s; };

/* as in Cornell's data, mirrored left to right since its x points left: the short box's front faces the red wall,
   the tall box's the green wall */
static const struct box short_box = {{0.67f, 0.15f, 0.35f}, {0.15f, 0.15f, 0.15f}, 0.9563f, 0.2924f};   /* +17 deg */
static const struct box tall_box = {{0.34f, 0.30f, 0.64f}, {0.15f, 0.30f, 0.15f}, 0.9563f, -0.2924f};   /* -17 deg */

/* the pedestal under the diamond, its top just below the stone's lowest point (0.193) */
static const struct box pedestal = {{0.50f, 0.085f, 0.55f}, {0.24f, 0.085f, 0.24f}, 1.0f, 0.0f};

/* the tall box replaced by a glass sphere floating above the floor, after Jensen's "Cornell box with glass sphere"
   (graphics.ucsd.edu/~henrik/images/cbox.html), so it throws a caustic onto the floor */
static const struct sphere glass_sphere = {{0.32f, 0.36f, 0.58f}, 0.17f, GLASS};

/* smallpt's mirror sphere at (27, 16.5, 47) and glass one at (73, 16.5, 78), radius 16.5 */
static const struct sphere mirror_ball = {{0.3186f, 0.2022f, 1.5074f}, 0.2022f, MIRROR};
static const struct sphere glass_ball = {{0.8824f, 0.2022f, 1.1275f}, 0.2022f, GLASS};

/* A convex polyhedron: the space inside all its facets' planes (n, d with n . p <= d inside), so a ray is clipped
   against each plane in turn, as hit_box does with six; bound, a sphere round it, to skip the planes for rays that
   miss it and to aim photons at. */
struct polyhedron { float (*planes)[4]; int nplanes; const struct sphere *bound; int mat; };

/* a round brilliant (diamond.h, from make_diamond.py) just above the pedestal, its table nearly level under the
   lights */
#include "diamond.h"
#ifndef DIAMOND_SIZE
#define DIAMOND_SIZE 0.42f    /* the girdle's diameter */
#define DIAMOND_TILT 0.20f    /* radians the table turns towards the camera, about x: nearly level, for a camera
                                 looking down into it */
#define DIAMOND_YAW 0.20f     /* and about y, so the facets do not line up with the walls */
#endif
static const vec diamond_at = {0.50f, 0.36f, 0.55f};   /* the girdle's middle */
static float diamond_world[DIAMOND_PLANES][4];
static const struct sphere diamond_bound = {{0.50f, 0.36f, 0.55f}, DIAMOND_RADIUS * DIAMOND_SIZE + 1e-3f, DIAMOND};
static const struct polyhedron diamond = {diamond_world, DIAMOND_PLANES, &diamond_bound, DIAMOND};

/* the planes turned, scaled and moved into the room */
static void place_diamond(void) {
    float ct = cos_(DIAMOND_TILT), st = sin_(DIAMOND_TILT), cy = cos_(DIAMOND_YAW), sy = sin_(DIAMOND_YAW);
    for (int i = 0; i < DIAMOND_PLANES; i++) {
        const float *q = diamond_planes[i];
        vec n = v3(q[0], ct * q[1] + st * q[2], -st * q[1] + ct * q[2]);   /* +y towards -z, the camera */
        n = v3(cy * n.x + sy * n.z, n.y, -sy * n.x + cy * n.z);
        diamond_world[i][0] = n.x;
        diamond_world[i][1] = n.y;
        diamond_world[i][2] = n.z;
        diamond_world[i][3] = DIAMOND_SIZE * q[3] + dot(n, diamond_at);
    }
}

static int hit_rect(const struct rect *r, vec o, vec d, float tmax, struct hit *h) {
    float dn = comp(d, r->axis);
    if (dn > -1e-6f && dn < 1e-6f) return 0;
    float t = (r->pos - comp(o, r->axis)) / dn;
    if (t < 1e-4f || t >= tmax) return 0;
    vec p = add(o, mul(d, t));
    int ua = (r->axis + 1) % 3, ub = (r->axis + 2) % 3;
    /* a/b bounds are given in (x, z) for horizontal rects and in the remaining axes otherwise */
    float pa = comp(p, r->axis == 1 ? 0 : ua), pb = comp(p, r->axis == 1 ? 2 : ub);
    if (pa < r->a0 || pa > r->a1 || pb < r->b0 || pb > r->b1) return 0;
    h->t = t;
    h->n = h->ns = v3(r->axis == 0, r->axis == 1, r->axis == 2);
    h->mat = r->mat;
    return 1;
}

static int hit_box(const struct box *b, vec o, vec d, float tmax, struct hit *h) {
    /* into box space: rotate by -angle about y */
    vec lo = sub(o, b->center);
    lo = v3(b->c * lo.x - b->s * lo.z, lo.y, b->s * lo.x + b->c * lo.z);
    vec ld = v3(b->c * d.x - b->s * d.z, d.y, b->s * d.x + b->c * d.z);
    float t0 = 1e-4f, t1 = tmax;
    int axis = -1;
    for (int k = 0; k < 3; k++) {
        float oo = comp(lo, k), dd = comp(ld, k), hh = comp(b->half, k);
        if (dd > -1e-9f && dd < 1e-9f) {
            if (oo < -hh || oo > hh) return 0;
            continue;
        }
        float inv = 1.0f / dd;
        float ta = (-hh - oo) * inv, tb = (hh - oo) * inv;
        if (ta > tb) { float tmp = ta; ta = tb; tb = tmp; }
        if (ta > t0) { t0 = ta; axis = k; }
        if (tb < t1) t1 = tb;
        if (t0 > t1) return 0;
    }
    if (axis < 0) return 0;  /* ray starts inside the box */
    vec ln = v3(axis == 0, axis == 1, axis == 2);
    /* back to world space: rotate by +angle */
    h->t = t0;
    h->n = h->ns = v3(b->c * ln.x + b->s * ln.z, ln.y, -b->s * ln.x + b->c * ln.z);
    h->mat = WHITE;
    return 1;
}

/* the nearer crossing ahead of o, or the farther one when o is inside; n points out of the sphere */
static int hit_sphere(const struct sphere *s, vec o, vec d, float tmax, struct hit *h) {
    vec oc = sub(o, s->center);
    float b = dot(oc, d), c = dot(oc, oc) - s->r * s->r, disc = b * b - c;
    if (disc < 0) return 0;
    float q = __builtin_sqrtf(disc), t = -b - q;
    if (t < 1e-4f) t = -b + q;
    if (t < 1e-4f || t >= tmax) return 0;
    h->t = t;
    h->n = h->ns = mul(sub(add(o, mul(d, t)), s->center), 1.0f / s->r);
    h->mat = s->mat;
    return 1;
}

/* where a ray enters the polyhedron, or leaves it when o is inside; n the facet's outward normal */
static int hit_polyhedron(const struct polyhedron *ph, vec o, vec d, float tmax, struct hit *h) {
    vec oc = sub(o, ph->bound->center);
    float b = dot(oc, d), c = dot(oc, oc) - ph->bound->r * ph->bound->r;
    if (c > 0 && (b > 0 || b * b < c)) return 0;   /* misses the sphere round it */
    float tin = -1e30f, tout = 1e30f;
    int in = -1, out = -1;
    for (int i = 0; i < ph->nplanes; i++) {
        const float *q = ph->planes[i];
        float dn = q[0] * d.x + q[1] * d.y + q[2] * d.z, dist = q[3] - (q[0] * o.x + q[1] * o.y + q[2] * o.z);
        if (dn > -1e-9f && dn < 1e-9f) {
            if (dist < 0) return 0;   /* parallel, and outside this facet */
            continue;
        }
        float t = dist / dn;
        if (dn < 0) {
            if (t > tin) { tin = t; in = i; }
        } else if (t < tout) {
            tout = t;
            out = i;
        }
        if (tin > tout) return 0;
    }
    float t = tin > 1e-4f ? tin : tout;
    int i = tin > 1e-4f ? in : out;
    if (i < 0 || t < 1e-4f || t >= tmax) return 0;
    h->t = t;
    h->n = h->ns = v3(ph->planes[i][0], ph->planes[i][1], ph->planes[i][2]);
    h->mat = ph->mat;
    return 1;
}

/* ---------- scenes ---------- */

enum { BOX, SPHERE, POLYHEDRON, MESH };
struct object { int kind; const void *shape; };   /* shape: a struct box, sphere or polyhedron; the mesh is pt_mesh.c's */

#define MAX_OBJECTS 2
struct scene {
    const struct room *room;
    struct object objects[MAX_OBJECTS];   /* tested in this order, which settles a tie between two at the same t */
    int nobjects;
    const struct sphere *targets[2];      /* what photons are aimed at: round the mirror and glass; none, no photons */
    int ntargets;
    void (*prepare)(void);                /* run when the scene is set */
};

static const struct scene scenes[] = {
    [PT_SCENE_CORNELL] = {&cornell_room, {{BOX, &short_box}, {BOX, &tall_box}}, 2},
    [PT_SCENE_GLASS] = {&cornell_room, {{BOX, &short_box}, {SPHERE, &glass_sphere}}, 2, {&glass_sphere}, 1},
    [PT_SCENE_MESH] = {&cornell_room, {{BOX, &short_box}, {MESH, 0}}, 2, {&glass_bound}, 1},
    [PT_SCENE_JENSEN] = {&jensen_room, {{SPHERE, &mirror_ball}, {SPHERE, &glass_ball}}, 2, {&mirror_ball, &glass_ball}, 2},
    [PT_SCENE_DIAMOND] = {&jeweller_room, {{POLYHEDRON, &diamond}, {BOX, &pedestal}}, 2, {&diamond_bound}, 1,
                          place_diamond},
};

static const struct scene *scene = &scenes[PT_SCENE_CORNELL];

static int hit_object(const struct object *ob, vec o, vec d, float tmax, struct hit *h, int any) {
    switch (ob->kind) {
    case BOX: return hit_box(ob->shape, o, d, tmax, h);
    case SPHERE: return hit_sphere(ob->shape, o, d, tmax, h);
    case POLYHEDRON: return hit_polyhedron(ob->shape, o, d, tmax, h);
    default: return hit_mesh(o, d, tmax, h, any);
    }
}

int trace(vec o, vec d, float tmax, struct hit *best) {
    int found = 0;
    best->t = tmax;
    struct hit h;
    for (int i = 0; i < room->nrects; i++)
        if (hit_rect(&room->rects[i], o, d, best->t, &h)) { *best = h; found = 1; }
    for (int i = 0; i < scene->nobjects; i++)
        if (hit_object(&scene->objects[i], o, d, best->t, &h, 0)) { *best = h; found = 1; }
    return found;
}

int occluded(vec o, vec d, float tmax) {
    struct hit h;
    for (int i = 0; i < room->nrects; i++)
        if (!IS_LIGHT(room->rects[i].mat) && hit_rect(&room->rects[i], o, d, tmax, &h)) return 1;
    for (int i = 0; i < scene->nobjects; i++)
        if (hit_object(&scene->objects[i], o, d, tmax, &h, 1)) return 1;
    return 0;
}

int photon_targets(const struct sphere **targets) {
    for (int i = 0; i < scene->ntargets; i++) targets[i] = scene->targets[i];
    return scene->ntargets;
}

void pt_set_scene(int s) {
    scene = &scenes[s];
    if (scene->prepare) scene->prepare();
    room = scene->room;
    pt_set_camera(0, room->pitch, room->dist);
}

void pt_default_view(float *pitch, float *dist, float *pitch_lo, float *pitch_hi) {
    *pitch = room->pitch;
    *dist = room->dist;
    *pitch_lo = room->pitch_lo;
    *pitch_hi = room->pitch_hi;
}
