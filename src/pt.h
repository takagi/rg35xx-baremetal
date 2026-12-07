#ifndef PT_TRACER_H
#define PT_TRACER_H

/* Progressive path tracer for the Cornell box. Each call to pt_trace_rows() adds one sample per pixel to a set of
   rows, so a pass over the picture can be spread over several frames and several cores, in any order. */

/* traced at the screen's own resolution; PT_W x PT_H may be PT_OUT_W x PT_OUT_H divided by a whole number */
#define PT_W 640
#define PT_H 480
#define PT_OUT_W 640
#define PT_OUT_H 480
#ifndef PT_MAX_PARTS
#define PT_MAX_PARTS 4   /* the device's cores; the PC preview (host_pt.c) builds with more */
#endif

/* a new picture from the default camera, everything cleared */
void pt_init(void);

/* The camera orbits the middle of the box: yaw and pitch in radians, 0 and 0 looking straight into the open side;
   positive yaw turns the box to the left (the camera goes to the right) and positive pitch tilts its near side up
   (the camera goes down), as the D-pad turns the model in the viewer; dist from the middle, 1.85 the default. Call pt_restart()
   after it, before tracing again. */
void pt_set_camera(float yaw, float pitch, float dist);

/* The scene: Cornell's box, or the same with its tall box replaced by a glass sphere or a glass model, which throws
   a caustic onto the floor (pt_init leaves the scene as it is). Call pt_restart() after changing it, before tracing
   again. */
#define PT_SCENE_CORNELL 0
#define PT_SCENE_GLASS 1
#define PT_SCENE_MESH 2   /* the tall box replaced by a glass model, set by pt_set_mesh */
#define PT_SCENE_JENSEN 3   /* Jensen's box: no boxes, a mirror and a glass sphere, a blue right wall, a wider room */
#define PT_SCENE_DIAMOND 4   /* a round brilliant cut diamond on a pedestal in a jeweller's window */
/* also sets the scene's first view; pt_set_camera after it for another */
void pt_set_scene(int scene);

/* the scene's first view, with yaw 0: its pitch and distance for pt_set_camera; and the range the pitch may take */
void pt_default_view(float *pitch, float *dist, float *pitch_lo, float *pitch_hi);

/* the glass model for PT_SCENE_MESH: a .mesh as make_mesh.py writes it, closed (no holes), at most 12,000 vertices
   and 20,000 triangles; turned, scaled and stood on the floor, and its bounding volume hierarchy built */
void pt_set_mesh(const unsigned char *mesh);

/* a new picture, starting again with the first pass; cheap enough to call every frame */
void pt_restart(void);

/* Caustics by progressive photon mapping, for scenes with mirror or glass (pt_wants_photons). Before the first
   pass and after each pass, every part calls pt_shoot_photons, then one caller pt_build_photon_map, while nothing
   is tracing; the passes in between use that map. pt_restart keeps the map, so moving the camera needs no new
   one. Without a map such scenes still show caustics, from the path tracer alone and speckled. */
int pt_wants_photons(void);
void pt_shoot_photons(int part, int nparts);
void pt_build_photon_map(void);

/* The first pass goes coarse to fine, pixel by pixel: the caller traces every PT_FIRST_BLOCK-th pixel of every
   PT_FIRST_BLOCK-th row, then halves the spacing level by level, tracing only the pixels not done yet, and calls
   pt_first_pass_done() once every pixel has its sample. Until then the picture shows as a mosaic of squares, as
   fine as the tracing has got, which is also how the picture looks while the camera moves.
   pt_trace_points traces pixels x0, x0 + xstride, ... of row y; part is the caller's part (< PT_MAX_PARTS), for
   random numbers of its own, so parts may run at the same time on different cores. */
#define PT_FIRST_BLOCK 32
void pt_trace_points(int y, int x0, int xstride, int part);
void pt_first_pass_done(void);

/* later passes: one more sample for every pixel of the count rows first, first + stride, first + 2 * stride, ...;
   the nparts parts share them */
void pt_trace_rows(int first, int stride, int count, int part, int nparts);

/* full passes over the picture so far */
unsigned int pt_samples(void);

/* writes PT_OUT_W pixels of output row y as 0xFFRRGGBB */
void pt_render_row(int y, unsigned int *out);

#endif
