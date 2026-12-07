/* The Cornell box with its tall box replaced by a glass sphere, which throws a caustic onto the floor (cornell.c,
   pt.c). */
#include "cornell.h"
#include "pt.h"

const int cornell_scene = PT_SCENE_GLASS;
const unsigned char *const cornell_mesh = 0;

const struct app app_cornell_glass = {
    .name = "Cornell Box (Glass)",
    .frame_hz = 30,
    .start = cornell_start,
    .frame = cornell_frame,
    .report = cornell_report,
};

APP_HEADER(app_cornell_glass)
