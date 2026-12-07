#ifndef AUDIO_H
#define AUDIO_H

#include "core.h"

/* the codec, the DMA and the speaker amp on, playing silence (main.c, at boot) */
void audio_init(void);
/* keeps the ring quiet behind the DMA: often, at least every 170 ms (the core's loop, and the calls below) */
void audio_service(void);
/* how many samples audio_write takes now: up to AUDIO_AHEAD ahead of what is playing */
int audio_room(void);
/* 48 kHz, 16-bit mono; returns how many it took */
int audio_write(const short *s, int n);
/* a sound for the mixer (struct audio_sound, core.h), at volume 0..256; an id for audio_stop, or -1 */
int audio_play(const struct audio_sound *s, int volume);
void audio_stop(int id);
/* every voice, when the app goes: their sounds were in its memory */
void audio_stop_all(void);
/* the LINEOUT volume, 0x1f 0 dB down 1.5 dB a step to 0x02, 0x01 and 0 silent (volume.c sets it) */
void audio_lineout(int v);
void audio_stats(unsigned long *samples_played, unsigned int *fifos);

#define AUDIO_RATE  48000
#define AUDIO_AHEAD 3200   /* 67 ms: four frames at 60 a second */
#define AUDIO_VOICES 8     /* sounds the mixer plays at once */

#endif
