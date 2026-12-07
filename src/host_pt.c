/* PC-side preview of the path tracer: writes 640x480 PPM frames after each sample pass.
   build: gcc -O2 -DPT_MAX_PARTS=16 -pthread host_pt.c pt.c pt_scene.c pt_mesh.c pt_photon.c -o host_pt
   (with e.g. -DPT_DISPERSION=5.0f the diamond's colours spread 5 times as far as real, pt.c)
   usage: host_pt OUT_PREFIX SAMPLES [EVERY [YAW PITCH DIST [SCENE [MESH]]]]   (EVERY=0: only the last frame; the
   camera as in pt_set_camera, by default the first view; SCENE as in pt_set_scene, 0 Cornell's box, 1 with the glass
   sphere, 2 with a glass model, MESH, by default models/teapot.mesh, 3 Jensen's box: its first view is
   0 -0.0426 2.58, 4 the diamond).
   PT_NO_PHOTONS set in the environment: caustics by path tracing alone, without the photon map.
   Runs on as many threads as the PC has cores, up to PT_MAX_PARTS (build with e.g. -DPT_MAX_PARTS=16 -pthread);
   PT_THREADS in the environment sets the number. The picture depends on the number of threads, as each has its own
   random numbers. */
#include <stdio.h>
#include <stdlib.h>
#include <xmmintrin.h>
#include <pmmintrin.h>
#include <pthread.h>
#include <unistd.h>
#include "pt.h"

static unsigned char img[PT_OUT_H][PT_OUT_W][3];

static void write_frame(const char *prefix, unsigned int n) {
    unsigned int row[PT_OUT_W];
    for (int y = 0; y < PT_OUT_H; y++) {
        pt_render_row(y, row);
        for (int x = 0; x < PT_OUT_W; x++) {
            img[y][x][0] = (row[x] >> 16) & 0xFF;
            img[y][x][1] = (row[x] >> 8) & 0xFF;
            img[y][x][2] = row[x] & 0xFF;
        }
    }
    char path[256];
    snprintf(path, sizeof path, "%s_%05u.ppm", prefix, n);
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n%d %d\n255\n", PT_OUT_W, PT_OUT_H);
    fwrite(img, 1, sizeof img, f);
    fclose(f);
}

/* job(part, nparts) on nparts threads at once, as the device's run_parallel does on its cores */
static int nparts = 1;
static void (*job)(int part, int nparts);
static void *thread_main(void *arg) {
    job((int)(long)arg, nparts);
    return 0;
}
static void run_parallel(void (*j)(int part, int nparts)) {
    pthread_t t[PT_MAX_PARTS];
    job = j;
    for (long k = 1; k < nparts; k++) pthread_create(&t[k], 0, thread_main, (void *)k);
    j(0, nparts);
    for (int k = 1; k < nparts; k++) pthread_join(t[k], 0);
}

static void first_job(int part, int n) {
    for (int y = part; y < PT_H; y += n) pt_trace_points(y, 0, 1, part);
}
static void pass_job(int part, int n) { pt_trace_rows(0, 1, PT_H, part, n); }

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s OUT_PREFIX SAMPLES [EVERY [YAW PITCH DIST [SCENE [MESH]]]]\n", argv[0]);
        return 1;
    }
    _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
    _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
    unsigned int total = (unsigned int)atoi(argv[2]);
    unsigned int every = argc > 3 ? (unsigned int)atoi(argv[3]) : 0;
    nparts = getenv("PT_THREADS") ? atoi(getenv("PT_THREADS")) : (int)sysconf(_SC_NPROCESSORS_ONLN);
    if (nparts < 1) nparts = 1;
    if (nparts > PT_MAX_PARTS) nparts = PT_MAX_PARTS;
    pt_init();
    if (argc > 7) pt_set_scene(atoi(argv[7]));
    if (argc > 7 && atoi(argv[7]) == PT_SCENE_MESH) {
        const char *path = argc > 8 ? argv[8] : "models/teapot.mesh";
        FILE *f = fopen(path, "rb");
        if (!f) {
            perror(path);
            return 1;
        }
        static unsigned char mesh[4 << 20] __attribute__((aligned(16)));
        fread(mesh, 1, sizeof mesh, f);
        fclose(f);
        pt_set_mesh(mesh);
    }
    if (argc > 6) {
        pt_set_camera((float)atof(argv[4]), (float)atof(argv[5]), (float)atof(argv[6]));
        pt_restart();
    }
    if (pt_wants_photons() && !getenv("PT_NO_PHOTONS")) {
        run_parallel(pt_shoot_photons);
        pt_build_photon_map();
    }
    for (unsigned int n = 1; n <= total; n++) {
        if (n == 1) {
            /* the first pass in one go, every pixel of every row, then later passes row by row */
            run_parallel(first_job);
            pt_first_pass_done();
        } else {
            run_parallel(pass_job);
        }
        if ((every > 0 && n % every == 0) || n == total)
            write_frame(argv[1], n);
        if (pt_wants_photons() && !getenv("PT_NO_PHOTONS")) {   /* a new photon map for the next pass */
            run_parallel(pt_shoot_photons);
            pt_build_photon_map();
        }
    }
    return 0;
}
