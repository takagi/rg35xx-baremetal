#ifndef VIEWER_H
#define VIEWER_H

/* The model viewer (viewer.c): one mesh from make_mesh.py, turned with the D-pad. Each viewer app links it with
   its own mesh and defines viewer_model; its struct app points at the viewer_ functions. */
#include "core.h"

struct viewer_model {
    const unsigned char *mesh;   /* make_mesh.py's .mesh */
    const char *credit;          /* along the bottom of the screen */
    /* the view Start returns to: yaw about the vertical axis and pitch about the horizontal one, in radians
       (negative pitch looks down on the model), and the distance from its middle; the mesh's longest side is 2 */
    float yaw, pitch, dist;
};

extern const struct viewer_model viewer_model;

void viewer_start(const struct core *c, unsigned int seed);
void viewer_frame(const struct core *c, unsigned int held, unsigned int pressed, unsigned long deadline);
void viewer_report(const struct core *c);

#endif
