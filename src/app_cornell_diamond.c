/* A round brilliant cut diamond on a pedestal in a jeweller's window: dark velvet, a soft panel and four spotlights
   overhead (cornell.c, pt.c, diamond.h). */
#include "cornell.h"
#include "pt.h"

const int cornell_scene = PT_SCENE_DIAMOND;
const unsigned char *const cornell_mesh = 0;

const struct app app_cornell_diamond = {
    .name = "Diamond",
    .frame_hz = 30,
    .start = cornell_start,
    .frame = cornell_frame,
    .report = cornell_report,
};

APP_HEADER(app_cornell_diamond)
