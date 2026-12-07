/* Sound: the H616/H700 audio codec playing a ring of samples that the DMA carries to it on its own.

   The codec: 48 kHz, 16-bit mono (the same sample on LINEOUT L and R; the speaker amp adds the two), DAC, mixers
   and LINEOUT on at full volume as the stock device tree has it, the amp switched on by PI5. Its power, the
   PMIC's CLDO1, main.c sets to 3.3 V first (speaker_power()).

   The DMA: two descriptors, each half of the ring, linked to each other, so the channel goes round and round
   without the CPU; each time the codec's FIFO runs down to TXTL it carries another block. The DMA reads DRAM
   past the caches, so every write to the ring is cleaned out to memory.

   Apps write ahead of where the DMA reads, at most AUDIO_AHEAD samples; audio_service() zeroes what has been
   played, so a ring nobody writes to goes quiet instead of playing its last 170 ms over and over.

   Two things add into the ring, so they sound together: what an app writes (audio_write), and the mixer's
   voices, sounds an app asked to have played (audio_play), each at its own rate and volume. The mixer keeps
   its voices mixed AUDIO_AHEAD ahead; a new voice goes in at once over what is already mixed, so it starts in
   about 2 ms (the 64 samples past the DMA). */
#include "audio.h"
#include "audio_fir.h"

typedef unsigned int u32;
typedef unsigned long u64;
#define REG(a) (*(volatile u32 *)(a))

#define CCU             0x03001000UL
#define PLL_AUDIO_CTRL  REG(CCU + 0x078)
#define PLL_AUDIO_PAT0  REG(CCU + 0x178)
#define DMA_BGR         REG(CCU + 0x70C)
#define MBUS_GATE       REG(CCU + 0x804)
#define CODEC_1X_CLK    REG(CCU + 0xA50)
#define CODEC_4X_CLK    REG(CCU + 0xA54)
#define CODEC_BGR       REG(CCU + 0xA5C)

#define AC              0x05096000UL
#define AC_DAC_DPC      REG(AC + 0x000)
#define AC_DAC_FIFOC    REG(AC + 0x010)
#define AC_DAC_FIFOS    REG(AC + 0x014)
#define AC_DAC_TXDATA_A (AC + 0x020)
#define AC_DAC_CNT      REG(AC + 0x024)
#define AC_DAC_REG      REG(AC + 0x310)
#define AC_MIXER_REG    REG(AC + 0x314)
#define AC_RAMP_REG     REG(AC + 0x31C)

#define PI_CFG0         REG(0x0300B000UL + 8 * 0x24 + 0x00)
#define PI_DAT          REG(0x0300B000UL + 8 * 0x24 + 0x10)

#define DMA             0x03002000UL
#define CH              4                          /* a channel the stock U-Boot does not use */
#define DMA_EN          REG(DMA + 0x100 + CH * 0x40 + 0x00)
#define DMA_DESC_ADDR   REG(DMA + 0x100 + CH * 0x40 + 0x08)
#define DMA_CFG         REG(DMA + 0x100 + CH * 0x40 + 0x0C)
#define DMA_CUR_SRC     REG(DMA + 0x100 + CH * 0x40 + 0x10)
#define DMA_MODE        REG(DMA + 0x100 + CH * 0x40 + 0x28)

#define DRQ_DRAM  1
#define DRQ_CODEC 6

#define RING 8192                                  /* samples: 170 ms */

static short ring[RING] __attribute__((aligned(64)));
static struct desc {
    u32 cfg, src, dst, bcnt, para, link;
} descs[2] __attribute__((aligned(64)));

static u64 played, written;   /* samples, counted from the start: what the DMA has read, and what apps wrote */
static u64 mixed;             /* how far the voices are mixed in */
static u32 last_read;         /* the DMA's place in the ring at the last audio_service() */
static int running;

static u64 now(void) { u64 t; __asm__ volatile("mrs %0, cntpct_el0" : "=r"(t)); return t; }
static u64 freq(void) { u64 f; __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(f)); return f ? f : 24000000UL; }
static void wait_us(u64 us) { u64 t = now(), n = freq() * us / 1000000; while (now() - t < n) { } }

/* write back [p, p + len) to memory, for the DMA */
static void clean(const void *p, u64 len) {
    u64 a = (u64)p & ~63UL, end = (u64)p + len;
    for (; a < end; a += 64)
        __asm__ volatile("dc cvac, %0" :: "r"(a) : "memory");
    __asm__ volatile("dsb sy" ::: "memory");
}

static u32 read_pos(void) {
    u32 off = DMA_CUR_SRC - (u32)(u64)ring;
    return off / 2 < RING ? off / 2 : 0;
}

void audio_init(void) {
    /* clocks: PLL_AUDIO at the manual's values for 24.576 MHz; the codec's 1X clock from what the manual calls 2X
       (from 1X the DAC took samples at 24 kHz), its 4X from 4X */
    PLL_AUDIO_PAT0 = 0xE000C49Bu;
    PLL_AUDIO_CTRL = 0xA8010F01u;
    for (u64 t = now(); !(PLL_AUDIO_CTRL & (1u << 28)) && now() - t < freq() / 100;) {
    }
    CODEC_1X_CLK = (1u << 31) | (1u << 24);
    CODEC_4X_CLK = (1u << 31) | (2u << 24);
    CODEC_BGR = 0;
    wait_us(1000);
    CODEC_BGR = (1u << 16) | 1u;
    DMA_BGR |= (1u << 16) | 1u;
    MBUS_GATE |= 1u;                               /* the DMA's way to DRAM */
    wait_us(1000);

    /* the codec: 48 kHz, mono, 16-bit samples in TXDATA[15:0], DRQ while the FIFO holds 64 or fewer (TXTL) */
    AC_DAC_FIFOC = (0u << 29) | (3u << 24) | (0x40u << 8) | (1u << 6) | 1u;
    AC_DAC_DPC = 1u << 31;
    AC_MIXER_REG = (AC_MIXER_REG & 0x3ffu) | (1u << 21) | (1u << 20) | (1u << 17) | (1u << 16) | (1u << 11) |
                   (1u << 10);
    AC_RAMP_REG = (5u << 4) | 1u;
    AC_DAC_REG = (0x15u << 16) | (1u << 15) | (1u << 14) | (1u << 13) | (1u << 12) | (1u << 11) | (1u << 10) |
                 0x1fu;

    /* the ring, silent, and its two descriptors: DRAM, 16-bit, linear, blocks of 4, to the codec's TXDATA, 16-bit,
       fixed, blocks of 4 */
    for (int i = 0; i < RING; i++)
        ring[i] = 0;
    clean(ring, sizeof ring);
    u32 cfg = (1u << 25) | (1u << 24) | (1u << 22) | (DRQ_CODEC << 16) | (1u << 9) | (0u << 8) | (1u << 6) | DRQ_DRAM;
    for (int k = 0; k < 2; k++)
        descs[k] = (struct desc){cfg, (u32)(u64)(ring + k * RING / 2), (u32)AC_DAC_TXDATA_A, RING, 0,
                                 (u32)(u64)&descs[1 - k]};
    clean(descs, sizeof descs);

    DMA_EN = 0;
    DMA_MODE = 0;                                  /* wait mode both ways */
    DMA_DESC_ADDR = (u32)(u64)&descs[0];
    DMA_EN = 1;
    AC_DAC_FIFOC |= 1u << 4;                       /* DRQ on */

    PI_CFG0 = (PI_CFG0 & ~(0xfu << 20)) | (1u << 20);
    PI_DAT |= 1u << 5;                             /* the amp on; it wants 100 ms before use */
    wait_us(100000);

    played = written = mixed = 0;
    last_read = read_pos();
    running = 1;
}

/* the mixer's voices */
static struct voice {
    const struct audio_sound *s;   /* 0 a free voice */
    u64 pos;                       /* in the sound, in 1/65536 of a sample */
    u32 step;                      /* the sound's rate over 48 kHz, likewise */
    int volume;                    /* 0..256 */
    u32 serial;                    /* to tell a voice from a later sound in it */
} voices[AUDIO_VOICES];
static u32 serials;

/* the sound's sample i, 16-bit: 0 outside it, or round again if it loops */
static int sample_at(const struct audio_sound *s, int i) {
    if (i < 0 || i >= s->count) {
        if (!s->loop) return 0;
        i %= s->count;
        if (i < 0) i += s->count;
    }
    if (s->bits == 8) return ((int)((const unsigned char *)s->data)[i] - 128) << 8;
    return ((const short *)s->data)[i];
}

static short add(short a, int b) {
    int x = a + b;
    return (short)(x > 32767 ? 32767 : x < -32768 ? -32768 : x);
}

/* the voice v into the ring from sample `from` (counted from the start) up to `to`; 0 once it has ended.

   Between the sound's own samples by the filter in audio_fir.h, not a straight line: a straight line from 11 kHz
   up to 48 kHz leaves copies of the sound above 5.5 kHz (around 11, 22, 33 kHz less their tones), heard as a
   faint hiss under it; the filter takes away all above 0.45 of the sound's rate. */
static int mix_voice(struct voice *v, u64 from, u64 to) {
    const struct audio_sound *s = v->s;
    for (u64 t = from; t < to; t++) {
        int i = (int)(v->pos >> 16);
        if (i >= s->count) {
            if (!s->loop) {
                v->s = 0;
                return 0;
            }
            v->pos -= (u64)s->count << 16;
            i -= s->count;
        }
        const short *h = fir[(v->pos & 0xffff) * FIR_PHASES >> 16];
        int base = i - (FIR_TAPS / 2 - 1);
        long acc = 0;
        if (base >= 0 && base + FIR_TAPS <= s->count) {
            if (s->bits == 8) {
                const unsigned char *d = (const unsigned char *)s->data + base;
                for (int j = 0; j < FIR_TAPS; j++) acc += (long)h[j] * (((int)d[j] - 128) << 8);
            } else {
                const short *d = (const short *)s->data + base;
                for (int j = 0; j < FIR_TAPS; j++) acc += (long)h[j] * d[j];
            }
        } else {
            for (int j = 0; j < FIR_TAPS; j++) acc += (long)h[j] * sample_at(s, base + j);
        }
        int x = (int)(acc >> 14);
        u32 k = (u32)(t % RING);
        ring[k] = add(ring[k], x * v->volume >> 8);
        v->pos += v->step;
    }
    return 1;
}

/* clean ring samples [from, to), counted from the start */
static void clean_span(u64 from, u64 to) {
    if (to <= from) return;
    u32 a = (u32)(from % RING), n = (u32)(to - from);
    if (a + n <= RING) clean(ring + a, (u64)n * 2);
    else clean(ring + a, (u64)(RING - a) * 2), clean(ring, (u64)(a + n - RING) * 2);
}

static void mix_ahead(void) {
    u64 to = played + AUDIO_AHEAD;
    if (mixed < played + 64) mixed = played + 64;
    if (mixed >= to) return;
    for (int k = 0; k < AUDIO_VOICES; k++)
        if (voices[k].s) mix_voice(&voices[k], mixed, to);
    clean_span(mixed, to);
    mixed = to;
}

void audio_service(void) {
    if (!running) return;
    u32 r = read_pos();
    u32 n = (r - last_read + RING) % RING;
    /* zero what has been played since, a piece on each side of the ring's end */
    for (u32 i = last_read, k = 0; k < n; k++, i = (i + 1) % RING)
        ring[i] = 0;
    if (n) {
        if (last_read + n <= RING) clean(ring + last_read, n * 2);
        else clean(ring + last_read, (RING - last_read) * 2), clean(ring, (last_read + n - RING) * 2);
    }
    last_read = r;
    played += n;
    if (written < played) written = played;      /* the app fell behind: start again just after the DMA */
    mix_ahead();
}

int audio_play(const struct audio_sound *s, int volume) {
    if (!running || !s || s->count < 2 || s->rate <= 0) return -1;
    audio_service();
    /* a free voice, else the one that has played longest */
    int k = 0;
    for (int j = 0; j < AUDIO_VOICES; j++) {
        if (!voices[j].s) { k = j; break; }
        if (serials - voices[j].serial > serials - voices[k].serial) k = j;   /* the oldest */
    }
    struct voice *v = &voices[k];
    v->s = s;
    v->pos = 0;
    v->step = (u32)(((u64)s->rate << 16) / AUDIO_RATE);
    v->volume = volume < 0 ? 0 : volume > 256 ? 256 : volume;
    v->serial = ++serials;
    /* at once, over what is already mixed */
    u64 from = played + 64;
    if (from < mixed) {
        mix_voice(v, from, mixed);
        clean_span(from, mixed);
    }
    return (int)(k | (v->serial & 0x7ffffffu) << 4);
}

void audio_stop(int id) {
    if (id < 0) return;
    if ((id & 15) >= AUDIO_VOICES) return;
    struct voice *v = &voices[id & 15];
    if ((id & 15) < AUDIO_VOICES && (v->serial & 0x7ffffffu) == (u32)id >> 4) v->s = 0;
}

void audio_stop_all(void) {
    for (int k = 0; k < AUDIO_VOICES; k++)
        voices[k].s = 0;
}

void audio_lineout(int v) {
    AC_DAC_REG = (AC_DAC_REG & ~0x1fu) | ((unsigned)v & 0x1fu);
}

int audio_room(void) {
    audio_service();
    if (!running) return 0;
    u64 ahead = written - played;
    return ahead >= AUDIO_AHEAD ? 0 : (int)(AUDIO_AHEAD - ahead);
}

int audio_write(const short *s, int n) {
    int room = audio_room();
    if (n > room) n = room;
    /* a little past where the DMA reads, for what it has already taken into its own FIFO */
    u32 w = (u32)((written - played + last_read + 64) % RING);
    for (int k = 0; k < n; k++)
        ring[(w + k) % RING] = add(ring[(w + k) % RING], s[k]);   /* over the voices */
    if (n) {
        if (w + n <= RING) clean(ring + w, (u64)n * 2);
        else clean(ring + w, (RING - w) * 2), clean(ring, (w + n - RING) * 2);
    }
    written += n;
    return n;
}

void audio_stats(unsigned long *samples_played, unsigned int *fifos) {
    audio_service();
    *samples_played = played;
    *fifos = AC_DAC_FIFOS;
}
