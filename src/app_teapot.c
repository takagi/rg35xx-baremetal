/* The Utah teapot in the model viewer (viewer.c): 3,644 vertices, 6,320 triangles. */
#include "viewer.h"

extern const unsigned char teapot_mesh[];

/* three-quarter view with the spout towards the camera, from above enough to see into the lid's rim; wide and
   low, so the camera comes close */
const struct viewer_model viewer_model = {
    .mesh = teapot_mesh,
    .credit = "Utah teapot, Martin Newell 1975",
    .yaw = 0.6f,
    .pitch = -0.35f,
    .dist = 3.6f,
};

const struct app app_teapot = {
    .name = "Utah Teapot",
    .frame_hz = 0,
    .start = viewer_start,
    .frame = viewer_frame,
    .report = viewer_report,
};

APP_HEADER(app_teapot)
