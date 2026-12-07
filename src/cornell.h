#ifndef CORNELL_H
#define CORNELL_H

/* The Cornell box app (cornell.c). Each app built on it links it with the path tracer (pt.c, pt_scene.c, pt_mesh.c,
   pt_photon.c), defines cornell_scene and cornell_mesh and points its struct app at the cornell_ functions. */
#include "core.h"

extern const int cornell_scene;   /* PT_SCENE_ in pt.h */
extern const unsigned char *const cornell_mesh;   /* the glass model for PT_SCENE_MESH (pt_set_mesh), else 0 */

void cornell_start(const struct core *c, unsigned int seed);
void cornell_frame(const struct core *c, unsigned int held, unsigned int pressed, unsigned long deadline);
void cornell_report(const struct core *c);

#endif
