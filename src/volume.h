#ifndef VOLUME_H
#define VOLUME_H

#include <stdint.h>

/* The side buttons (Vol+ PE1, Vol- PE2) set the codec's LINEOUT volume, which every app's sound goes through, in 16
   steps of 3 dB, the lowest silent. While it changes, a bar on the left edge, by the buttons, shows the level: it
   slides in, dents where it was pressed and springs back, stretches at either end when pushed past it, and slides
   out a moment after the last press. */

/* at boot, after audio_init: the default level; fb is the framebuffer U-Boot shows, which tells whether its
   display layer is where the bar's layer is looked for */
void volume_init(volatile uint32_t *fb, int width, int height, uint64_t timer_freq);
/* every turn of the core's loop, with the buttons as read now (bit 0 Vol+, bit 1 Vol-) */
void volume_keys(unsigned keys, uint64_t now);
/* moves the bar on and draws it, on a display channel of its own blended over the framebuffer (so whatever the app draws,
   and whenever, the bar stays); call after each frame of the app or the menu */
void volume_draw(uint64_t now);

#define VOL_UP   1u
#define VOL_DOWN 2u

#endif
