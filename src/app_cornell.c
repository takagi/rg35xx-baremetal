/* The Cornell box as in Cornell's data, path traced (cornell.c, pt.c). */
#include "cornell.h"
#include "pt.h"

const int cornell_scene = PT_SCENE_CORNELL;
const unsigned char *const cornell_mesh = 0;

const struct app app_cornell = {
    .name = "Cornell Box",
    .frame_hz = 30,
    .start = cornell_start,
    .frame = cornell_frame,
    .report = cornell_report,
};

APP_HEADER(app_cornell)
