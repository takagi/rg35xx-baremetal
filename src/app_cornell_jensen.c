/* Henrik Wann Jensen's box: a mirror and a glass sphere in a room with a red and a blue wall, in the dimensions of
   smallpt (cornell.c, pt.c). */
#include "cornell.h"
#include "pt.h"

const int cornell_scene = PT_SCENE_JENSEN;
const unsigned char *const cornell_mesh = 0;

const struct app app_cornell_jensen = {
    .name = "Cornell Box (Jensen)",
    .frame_hz = 30,
    .start = cornell_start,
    .frame = cornell_frame,
    .report = cornell_report,
};

APP_HEADER(app_cornell_jensen)
