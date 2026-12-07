/* A pattern for checking where the screen starts: a line every 20px, red every 100px, green on the
   first column and blue on the last, so a shifted or cut-off picture shows at once. Redrawn every frame so the
   menu leaves no trace. */
#include "core.h"

static int width;

static void row(int y, unsigned int *out, int part) {
    (void)y;
    (void)part;
    for (int x = 0; x < width; x++)
        out[x] = x == 0 ? 0xff00ff00u : x == width - 1 ? 0xff0000ffu :
                 x % 100 == 0 ? 0xffff0000u : x % 20 == 0 ? 0xff404040u : 0xff000000u;
}

static void start(const struct core *c, unsigned int seed) {
    (void)seed;
    width = c->width;
}

static void frame(const struct core *c, unsigned int held, unsigned int pressed, unsigned long deadline) {
    (void)held;
    (void)pressed;
    (void)deadline;
    c->draw_rows(row);
}

const struct app app_calib = {
    .name = "Calibration Lines",
    .frame_hz = 30,
    .start = start,
    .frame = frame,
};

APP_HEADER(app_calib)
