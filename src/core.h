#ifndef CORE_H
#define CORE_H

/* What the core (main.c) gives an app, and what an app tells the core. Apps use nothing else of the core: each is
   linked on its own to run at APP_BASE (linker_app.ld), and build.sh packs them after the core in the
   boot partition. The core copies the chosen one to APP_BASE, clears its bss and calls it through its header. */

/* bump when struct core or struct app change shape; the core refuses apps built for another */
#define CORE_ABI 5

/* where apps run: below the device tree U-Boot leaves at 0x44000000, which the core reads at boot */
#define APP_BASE  0x41000000UL
#define APP_LIMIT 0x44000000UL

/* buttons, as bits of the held and pressed masks the core passes to frame() */
#define BTN_A      (1u << 0)
#define BTN_B      (1u << 1)
#define BTN_X      (1u << 2)
#define BTN_Y      (1u << 3)
#define BTN_START  (1u << 4)
#define BTN_SELECT (1u << 5)
#define BTN_UP     (1u << 6)
#define BTN_DOWN   (1u << 7)
#define BTN_LEFT   (1u << 8)
#define BTN_RIGHT  (1u << 9)
#define BTN_L1     (1u << 10)
#define BTN_R1     (1u << 11)
#define BTN_L2     (1u << 12)
#define BTN_R2     (1u << 13)
#define BTN_MENU   (1u << 14)   /* the core keeps this one for its menu */

/* a sound for the mixer (audio_play): count samples at rate a second, 8-bit unsigned (as Doom and WAV files
   keep them) or 16-bit signed, mono; loop plays it round and round until stopped. It must stay where it is
   while it plays. */
struct audio_sound {
    const void *data;
    int count, rate, bits, loop;
};

/* the most parts run_parallel splits work into */
#define CORE_MAX_PARTS 4

struct core {
    volatile unsigned int *fb;   /* 0xFFRRGGBB, width x height, rows width apart */
    int width, height;
    unsigned long timer_freq;    /* ticks a second */
    unsigned long (*ticks)(void);
    /* job(part, nparts) for every part in 0..nparts-1, at the same time on different cores; returns when all
       are done. nparts is at most CORE_MAX_PARTS. */
    void (*run_parallel)(void (*job)(int part, int nparts));
    /* the whole screen, a row at a time: row(y, out, part) fills out with width pixels of row y, on all cores,
       part telling which core's call it is */
    void (*draw_rows)(void (*row)(int y, unsigned int *out, int part));
    /* to the UART, without waiting */
    void (*print)(const char *s);
    void (*print_dec)(unsigned long v);
    /* sound: 48 kHz (audio_rate), 16-bit mono. audio_write takes up to audio_room() samples, which play
       after those written before; at most about 67 ms can wait to be played, and when none are waiting it is
       quiet. Returns how many it took. */
    int audio_rate;
    int (*audio_room)(void);
    int (*audio_write)(const short *s, int n);
    /* the mixer: play s at volume (0..256, 256 as it is), over whatever else is playing, up to 8 at once (past
       that the oldest stops); starts within a few ms. Returns an id for audio_stop, or below 0. Every sound
       stops when the app goes. */
    int (*audio_play)(const struct audio_sound *s, int volume);
    void (*audio_stop)(int id);
    /* the SD card, in 512-byte sectors, buffers 4-byte aligned; each returns 0, or below 0 on an error.
       card_read reads any of the card. The save area, save_sectors long (0 with no card), is the only part that
       can be written: save_read and save_write count from its start, and refuse anything past its end. */
    int (*card_read)(unsigned long lba, unsigned int n, void *buf);
    unsigned long save_sectors;
    int (*save_read)(unsigned long sector, unsigned int n, void *buf);
    int (*save_write)(unsigned long sector, unsigned int n, const void *buf);
};

struct app {
    const char *name;            /* as the menu shows it */
    /* how many times a second to call frame(); 0 calls it again as soon as it returns */
    unsigned int frame_hz;
    /* when chosen from the menu (and at boot for the first app); seed differs every time */
    void (*start)(const struct core *c, unsigned int seed);
    /* one frame: held are the buttons down now, pressed those that went down since the last frame. It should
       return by deadline (in ticks) when frame_hz is set; the core then waits out the rest of the frame. */
    void (*frame)(const struct core *c, unsigned int held, unsigned int pressed, unsigned long deadline);
    /* about once a second, after the core's own frame-rate line; may be 0 */
    void (*report)(const struct core *c);
    /* when the app is left for the menu (and so before another app), to save what it would keep;
       may be 0 */
    void (*leave)(const struct core *c);
};

/* The first bytes of every app image. Its pointers are addresses at APP_BASE. */
#define APP_MAGIC 0x50414752u   /* "RGAP" */
struct app_header {
    unsigned int magic, abi;
    const struct app *app;
    char *bss_start, *bss_end;  /* for the core to clear before start() */
};

/* in each app: APP_HEADER(app_fluid) after its struct app */
#ifdef APP_NO_HEADER
#define APP_HEADER(a)
#else
#define APP_HEADER(a)                                                                          \
    extern char __bss_start[], __bss_end[];                                                    \
    __attribute__((section(".app_header"), used)) const struct app_header app_header = {      \
        APP_MAGIC, CORE_ABI, &(a), __bss_start, __bss_end,                                     \
    };
#endif

#endif
