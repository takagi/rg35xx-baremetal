#ifndef FLUID_SIM_H
#define FLUID_SIM_H

#define NX 128
#define NY 96
#define FLUID_W 640
#define FLUID_H 480

void fluid_init(void);
void fluid_step(void);
void fluid_clear_density(void);

/* switches to the next way of colouring the smoke, wrapping back to the first */
void fluid_next_style(void);

/* how far (in pixels) the flow carries a point at pixel position (px, py) in one frame */
void fluid_velocity_at(float px, float py, float *dx, float *dy);

/* writes FLUID_W pixels of row y as 0xFFRRGGBB; part is the fluid_run_parallel part calling it (0 outside one),
   so rows rendered at the same time use separate scratch */
void fluid_render_row(int y, unsigned int *out, int part);

/* fluid_step adds the time spent in each phase to fluid_phase_ticks, measured with fluid_ticks(),
   which the platform provides; the caller reads and resets the totals */
enum { PHASE_SOURCE, PHASE_VORTICITY, PHASE_PRESSURE, PHASE_ADVECT_VEL, PHASE_DENS, NPHASES };
extern unsigned long fluid_phase_ticks[NPHASES];
unsigned long fluid_ticks(void);

/* Runs job(part, nparts) for every part in 0..nparts-1 and returns when all have finished; parts may run at the
   same time on different cores. The platform provides it and picks nparts, at most FLUID_MAX_PARTS. */
#define FLUID_MAX_PARTS 4
void fluid_run_parallel(void (*job)(int part, int nparts));

/* a hash of the current density bits, to check that two builds compute exactly the same thing */
unsigned int fluid_checksum(void);

#endif
