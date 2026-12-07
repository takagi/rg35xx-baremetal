/* The glass model of PT_SCENE_MESH (a .mesh, as make_mesh.py writes), standing on the floor. The triangles go into
   a bounding volume hierarchy, built when the mesh is set: each node a box round its triangles, split in two by the
   surface area heuristic (build_node), so a ray tests only the few triangles it may hit. */
#include "pt_internal.h"

#define PT_MESH_MAX_VERTS 12000
#define PT_MESH_MAX_TRIS 20000
#define PT_BVH_LEAF 4
#ifndef MESH_HEIGHT
#define MESH_HEIGHT 0.40f          /* the model's height in the room */
#define MESH_X 0.33f               /* where it stands: the tall box's place */
#define MESH_Z 0.60f
#define MESH_YAW -0.80f            /* radians about y: the model turned a little towards the camera */
#endif
#ifndef MESH_LIFT
#define MESH_LIFT 0.10f            /* its lowest point above the floor: floating, as Jensen's glass sphere, so its
                                      caustic falls clear on the floor below it rather than hidden under it */
#endif

struct tri { vec a, e1, e2; unsigned short v[3]; };   /* a corner and the two edges from it, for Moller-Trumbore */
struct bvh_node { float lo[3], hi[3]; int first, count; };   /* count 0: an inner node, children first, first + 1 */

static vec mesh_ns[PT_MESH_MAX_VERTS];   /* vertex normals */
static struct tri tris[PT_MESH_MAX_TRIS];
static float centres[PT_MESH_MAX_TRIS][3];
static struct bvh_node nodes[2 * PT_MESH_MAX_TRIS];
static int ntris, nnodes;
struct sphere glass_bound = {{0, 0, 0}, 0, GLASS};   /* round the model: where photons are aimed */

static void swap_tris(int i, int j) {
    struct tri t = tris[i]; tris[i] = tris[j]; tris[j] = t;
    for (int k = 0; k < 3; k++) { float c = centres[i][k]; centres[i][k] = centres[j][k]; centres[j][k] = c; }
}

/* box round triangle i */
static void tri_bounds(int i, float lo[3], float hi[3]) {
    const struct tri *t = &tris[i];
    vec v[3] = {t->a, add(t->a, t->e1), add(t->a, t->e2)};
    for (int k = 0; k < 3; k++) {
        float a = comp(v[0], k), b = comp(v[1], k), c = comp(v[2], k);
        lo[k] = a < b ? (a < c ? a : c) : (b < c ? b : c);
        hi[k] = a > b ? (a > c ? a : c) : (b > c ? b : c);
    }
}

static void grow(float lo[3], float hi[3], const float l[3], const float h[3]) {
    for (int k = 0; k < 3; k++) {
        if (l[k] < lo[k]) lo[k] = l[k];
        if (h[k] > hi[k]) hi[k] = h[k];
    }
}

static float half_area(const float lo[3], const float hi[3]) {
    float x = hi[0] - lo[0], y = hi[1] - lo[1], z = hi[2] - lo[2];
    return x < 0 ? 0 : x * y + y * z + z * x;
}

/* Splits by the surface area heuristic: the triangles' centres are sorted into BVH_BINS slices along each axis, and
   the cut between slices that makes (area x triangles) of the two sides smallest wins, as a ray meets a box about
   in proportion to its area. Down to PT_BVH_LEAF triangles, or fewer when no cut pays. */
#define BVH_BINS 12
static void build_node(int ni, int first, int count) {
    struct bvh_node *n = &nodes[ni];
    float clo[3] = {1e30f, 1e30f, 1e30f}, chi[3] = {-1e30f, -1e30f, -1e30f};
    for (int k = 0; k < 3; k++) { n->lo[k] = 1e30f; n->hi[k] = -1e30f; }
    for (int i = first; i < first + count; i++) {
        float lo[3], hi[3];
        tri_bounds(i, lo, hi);
        grow(n->lo, n->hi, lo, hi);
        grow(clo, chi, centres[i], centres[i]);
    }
    n->first = first;
    n->count = count;
    if (count <= PT_BVH_LEAF) return;
    float best_cost = half_area(n->lo, n->hi) * (float)count;
    int best_axis = -1, best_cut = 0;
    for (int axis = 0; axis < 3; axis++) {
        float extent = chi[axis] - clo[axis];
        if (extent <= 0) continue;
        int bin_n[BVH_BINS] = {0};
        float bin_lo[BVH_BINS][3], bin_hi[BVH_BINS][3];
        for (int b = 0; b < BVH_BINS; b++)
            for (int k = 0; k < 3; k++) { bin_lo[b][k] = 1e30f; bin_hi[b][k] = -1e30f; }
        for (int i = first; i < first + count; i++) {
            int b = (int)((centres[i][axis] - clo[axis]) / extent * BVH_BINS);
            if (b >= BVH_BINS) b = BVH_BINS - 1;
            float lo[3], hi[3];
            tri_bounds(i, lo, hi);
            bin_n[b]++;
            grow(bin_lo[b], bin_hi[b], lo, hi);
        }
        /* areas and counts of everything right of each cut, then sweep from the left */
        float right_area[BVH_BINS], lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        int right_n[BVH_BINS], m = 0;
        for (int b = BVH_BINS - 1; b > 0; b--) {
            grow(lo, hi, bin_lo[b], bin_hi[b]);
            m += bin_n[b];
            right_area[b] = half_area(lo, hi);
            right_n[b] = m;
        }
        float llo[3] = {1e30f, 1e30f, 1e30f}, lhi[3] = {-1e30f, -1e30f, -1e30f};
        m = 0;
        for (int b = 1; b < BVH_BINS; b++) {
            grow(llo, lhi, bin_lo[b - 1], bin_hi[b - 1]);
            m += bin_n[b - 1];
            if (!m || !right_n[b]) continue;
            float cost = half_area(llo, lhi) * (float)m + right_area[b] * (float)right_n[b];
            if (cost < best_cost) {
                best_cost = cost;
                best_axis = axis;
                best_cut = b;
            }
        }
    }
    if (best_axis < 0) return;   /* no cut pays: a leaf, however many */
    /* the triangles left of the cut to the front */
    float extent = chi[best_axis] - clo[best_axis];
    int i = first, j = first + count - 1;
    while (i <= j) {
        int b = (int)((centres[i][best_axis] - clo[best_axis]) / extent * BVH_BINS);
        if (b >= BVH_BINS) b = BVH_BINS - 1;
        if (b < best_cut) i++;
        else swap_tris(i, j--);
    }
    int child = nnodes;
    nnodes += 2;
    n->first = child;
    n->count = 0;
    build_node(child, first, i - first);
    build_node(child + 1, i, first + count - i);
}

void pt_set_mesh(const unsigned char *mesh) {
    const unsigned int *head = (const unsigned int *)mesh;
    int nv = (int)head[1], nt = (int)head[2];
    if (nv > PT_MESH_MAX_VERTS || nt > PT_MESH_MAX_TRIS) nv = nt = 0;   /* too big: no model */
    const short *pos = (const short *)(mesh + 16);
    const signed char *nrm = (const signed char *)(mesh + 16 + ((6 * nv + 3) & ~3));
    const unsigned short *idx = (const unsigned short *)(mesh + 16 + ((6 * nv + 3) & ~3) + ((3 * nv + 3) & ~3));
    /* the model's longest side is -1..1 in the file; its height there, to scale it to MESH_HEIGHT */
    float ylo = 1e30f, yhi = -1e30f;
    for (int i = 0; i < nv; i++) {
        float y = pos[3 * i + 1] * (1.0f / 32767.0f);
        if (y < ylo) ylo = y;
        if (y > yhi) yhi = y;
    }
    float scale = nv ? MESH_HEIGHT / (yhi - ylo) : 0, c = cos_(MESH_YAW), s = sin_(MESH_YAW);
    /* turned about y, its lowest point MESH_LIFT above the floor */
    static vec world[PT_MESH_MAX_VERTS];
    for (int i = 0; i < nv; i++) {
        float x = pos[3 * i] * (1.0f / 32767.0f), y = pos[3 * i + 1] * (1.0f / 32767.0f), z = pos[3 * i + 2] * (1.0f / 32767.0f);
        world[i] = v3(MESH_X + scale * (c * x + s * z), MESH_LIFT + scale * (y - ylo), MESH_Z + scale * (-s * x + c * z));
        float nx = nrm[3 * i], ny = nrm[3 * i + 1], nz = nrm[3 * i + 2];
        mesh_ns[i] = norm(v3(c * nx + s * nz, ny, -s * nx + c * nz));
    }
    vec lo = v3(1e30f, 1e30f, 1e30f), hi = v3(-1e30f, -1e30f, -1e30f);
    for (int i = 0; i < nv; i++) {
        vec p = world[i];
        lo = v3(p.x < lo.x ? p.x : lo.x, p.y < lo.y ? p.y : lo.y, p.z < lo.z ? p.z : lo.z);
        hi = v3(p.x > hi.x ? p.x : hi.x, p.y > hi.y ? p.y : hi.y, p.z > hi.z ? p.z : hi.z);
    }
    /* round the box's centre, out to the farthest vertex: tighter than round the box, so fewer photons miss */
    glass_bound.center = mul(add(lo, hi), 0.5f);
    float r2 = 0;
    for (int i = 0; i < nv; i++) {
        vec e = sub(world[i], glass_bound.center);
        if (dot(e, e) > r2) r2 = dot(e, e);
    }
    glass_bound.r = __builtin_sqrtf(r2) + 1e-3f;
    for (int i = 0; i < nt; i++) {
        struct tri *t = &tris[i];
        for (int k = 0; k < 3; k++) t->v[k] = idx[3 * i + k];
        vec a = world[t->v[0]], b = world[t->v[1]], cc = world[t->v[2]];
        t->a = a;
        t->e1 = sub(b, a);
        t->e2 = sub(cc, a);
        centres[i][0] = (a.x + b.x + cc.x) * (1.0f / 3.0f);
        centres[i][1] = (a.y + b.y + cc.y) * (1.0f / 3.0f);
        centres[i][2] = (a.z + b.z + cc.z) * (1.0f / 3.0f);
    }
    ntris = nt;
    nnodes = 1;
    if (nt) build_node(0, 0, nt);
}

/* whether a ray (o, inverse direction inv) meets node n's box before tmax, and where it enters it */
static int hit_node(const struct bvh_node *n, vec o, vec inv, float tmax, float *entry) {
    float t0 = 0, t1 = tmax;
    float oo[3] = {o.x, o.y, o.z}, ii[3] = {inv.x, inv.y, inv.z};
    for (int k = 0; k < 3; k++) {
        float ta = (n->lo[k] - oo[k]) * ii[k], tb = (n->hi[k] - oo[k]) * ii[k];
        if (ta > tb) { float t = ta; ta = tb; tb = t; }
        if (ta > t0) t0 = ta;
        if (tb < t1) t1 = tb;
        if (t0 > t1) return 0;
    }
    *entry = t0;
    return 1;
}

/* the nearest hit before tmax; or, with any set, whether there is one at all (h untouched), for shadows */
int hit_mesh(vec o, vec d, float tmax, struct hit *h, int any) {
    if (!ntris) return 0;
    vec inv = v3(d.x != 0 ? 1.0f / d.x : 1e30f, d.y != 0 ? 1.0f / d.y : 1e30f, d.z != 0 ? 1.0f / d.z : 1e30f);
    /* nearer child first; the farther one waits on the stack with where the ray enters it, and is skipped if a hit
       has been found before that */
    int stack[64], sp = 0, ni = 0, best = -1;
    float stack_t[64], bu = 0, bv = 0, entry;
    if (!hit_node(&nodes[0], o, inv, tmax, &entry)) return 0;
    for (;;) {
        const struct bvh_node *n = &nodes[ni];
        if (!n->count) {
            float ta, tb;
            int a = hit_node(&nodes[n->first], o, inv, tmax, &ta), b = hit_node(&nodes[n->first + 1], o, inv, tmax, &tb);
            if (a && b) {
                int near = ta <= tb ? n->first : n->first + 1;
                stack_t[sp] = ta <= tb ? tb : ta;
                stack[sp++] = near == n->first ? n->first + 1 : n->first;
                ni = near;
                continue;
            }
            if (a || b) {
                ni = a ? n->first : n->first + 1;
                continue;
            }
        } else {
            for (int i = n->first; i < n->first + n->count; i++) {
                const struct tri *t = &tris[i];
                vec pv = cross(d, t->e2);
                float det = dot(t->e1, pv);
                if (det > -1e-12f && det < 1e-12f) continue;
                float id = 1.0f / det;
                vec tv = sub(o, t->a);
                float u = dot(tv, pv) * id;
                if (u < 0 || u > 1) continue;
                vec qv = cross(tv, t->e1);
                float v = dot(d, qv) * id;
                if (v < 0 || u + v > 1) continue;
                float tt = dot(t->e2, qv) * id;
                if (tt < 1e-4f || tt >= tmax) continue;
                if (any) return 1;
                tmax = tt;
                best = i;
                bu = u;
                bv = v;
            }
        }
        do {
            if (!sp) goto done;
            ni = stack[--sp];
        } while (stack_t[sp] >= tmax);
    }
done:
    if (best < 0) return 0;
    const struct tri *t = &tris[best];
    h->t = tmax;
    h->n = norm(cross(t->e1, t->e2));   /* counter-clockwise from outside: outward */
    vec ns = add(add(mul(mesh_ns[t->v[0]], 1.0f - bu - bv), mul(mesh_ns[t->v[1]], bu)), mul(mesh_ns[t->v[2]], bv));
    h->ns = dot(ns, h->n) > 0 ? norm(ns) : h->n;
    h->mat = GLASS;
    return 1;
}
