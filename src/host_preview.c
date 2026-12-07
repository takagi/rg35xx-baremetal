/* PC-side preview: runs fluid_sim.c and writes 640x480 PPM frames as the device would draw them.
   usage: host_preview OUT_PREFIX FRAMES [EVERY]   (EVERY=0: only the last frame)
   build with -DSTYLE=n to start from the n-th colouring, as if A had been pressed n times */
#include <stdio.h>
#include <stdlib.h>
#include <xmmintrin.h>
#include <pmmintrin.h>
#include "fluid_sim.h"

#define W FLUID_W
#define H FLUID_H

static unsigned char img[H][W][3];

/* phase timing is only reported on the device */
unsigned long fluid_ticks(void) {
    return 0;
}

void fluid_run_parallel(void (*job)(int part, int nparts)) {
    job(0, 1);
}

static void write_frame(const char *prefix, int n) {
    unsigned int row[W];
    for (int y = 0; y < H; y++) {
        fluid_render_row(y, row, 0);
        for (int x = 0; x < W; x++) {
            img[y][x][0] = (row[x] >> 16) & 0xFF;
            img[y][x][1] = (row[x] >> 8) & 0xFF;
            img[y][x][2] = row[x] & 0xFF;
        }
    }
    char path[256];
    snprintf(path, sizeof path, "%s_%05d.ppm", prefix, n);
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    fwrite(img, 1, sizeof img, f);
    fclose(f);
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s OUT_PREFIX FRAMES [EVERY]\n", argv[0]);
        return 1;
    }
    /* match the device, which runs with FPCR.FZ set */
    _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
    _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
    int frames = atoi(argv[2]);
    int every = argc > 3 ? atoi(argv[3]) : 0;
    fluid_init();
#ifdef STYLE
    for (int k = 0; k < STYLE; k++) fluid_next_style();
#endif
    for (int n = 1; n <= frames; n++) {
        fluid_step();
        if ((every > 0 && n % every == 0) || n == frames)
            write_frame(argv[1], n);
    }
    return 0;
}
