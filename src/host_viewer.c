/* PC-side still of a viewer app: link with viewer.c, text.c, the app's .c and mesh, built with -DAPP_NO_HEADER.
   usage: host_viewer OUT.ppm [YAW PITCH DIST]   (the app's start view if left out) */
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>
#include "viewer.h"

#define W 640
#define H 480

static unsigned int fb[W * H];
static unsigned long now;

static unsigned long ticks(void) {
    return now += 1000;
}

static void run_parallel(void (*job)(int part, int nparts)) {
    job(0, 1);
}

static void draw_rows(void (*row)(int y, unsigned int *out, int part)) {
    for (int y = 0; y < H; y++) row(y, &fb[y * W], 0);
}

static void print(const char *s) {
    (void)s;
}

static void print_dec(unsigned long v) {
    (void)v;
}

int main(int argc, char **argv) {
    if (argc != 2 && argc != 5) {
        fprintf(stderr, "usage: %s OUT.ppm [YAW PITCH DIST]\n", argv[0]);
        return 1;
    }
    struct viewer_model *m = (struct viewer_model *)&viewer_model;
    if (argc == 5) {
        /* the app's view is read-only data; open its page up to write another in */
        long page = sysconf(_SC_PAGESIZE);
        mprotect((void *)((unsigned long)m & -page), page * 2, PROT_READ | PROT_WRITE);
        m->yaw = atof(argv[2]);
        m->pitch = atof(argv[3]);
        m->dist = atof(argv[4]);
    }
    const struct core c = {fb, W, H, 1000000, ticks, run_parallel, draw_rows, print, print_dec};
    viewer_start(&c, 0);
    viewer_frame(&c, 0, 0, 0);
    FILE *f = fopen(argv[1], "wb");
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int i = 0; i < W * H; i++) {
        unsigned char p[3] = {fb[i] >> 16, fb[i] >> 8, fb[i]};
        fwrite(p, 1, 3, f);
    }
    fclose(f);
    return 0;
}
