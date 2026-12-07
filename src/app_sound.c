/* Sound Test: a tone, or music as a PC speaker plays it, through the core's sound (audio.c), which the
   DMA carries to the codec: each frame writes as much as the core takes.

   A: on / off. B: the tone, then each tune in turn (the Canon in chords, as the mixer lets it). Up / Down: louder / softer. Left / Right: the tone an octave down / up.
   X and Y: two sound effects through the core's mixer, over the rest and over each other: a laser, 8-bit at
   11025 Hz as Doom keeps its sounds, and a coin, 16-bit at 22050 Hz. */
#include "core.h"
#include "text.h"
#include "trig.h"

#define RATE 48000
#define TABLE 1024

static short sine[TABLE];
static unsigned int phase, step;   /* phase in 1/65536 of a table step */
static int freq = 440, level = 2;  /* amplitude 1/2^(11-level) of full scale: 1 is 1/1024, 8 is 1/8; with the amp
                                      at 3.3 V even 1/128 is loud */
static int on = 1, music;   /* 0 the tone, else tunes[music - 1] */
static unsigned long written;
static volatile unsigned int *fb;
static int width, dirty = 1;

/* music as a PC speaker plays it, square waves, a note at a time in each part. Notes in hundredths of a hertz
   (0 a rest).
   The opening of Beethoven's Fur Elise, after a POST beep, in sixteenths: */
#define C4 26163
#define E4 32963
#define GS4 41530
#define A4 44000
#define B4 49388
#define C5 52325
#define D5 58733
#define DS5 62225
#define E5 65926
#define BEEP 100000
struct note { int f, len; };
static const struct note elise[] = {
    {BEEP, 2}, {0, 6},
    {E5, 1}, {DS5, 1}, {E5, 1}, {DS5, 1}, {E5, 1}, {B4, 1}, {D5, 1}, {C5, 1},
    {A4, 2}, {0, 1}, {C4, 1}, {E4, 1}, {A4, 1}, {B4, 2}, {0, 1}, {E4, 1}, {GS4, 1}, {B4, 1},
    {C5, 2}, {0, 1}, {E4, 1}, {E5, 1}, {DS5, 1},
    {E5, 1}, {DS5, 1}, {E5, 1}, {B4, 1}, {D5, 1}, {C5, 1},
    {A4, 2}, {0, 1}, {C4, 1}, {E4, 1}, {A4, 1}, {B4, 2}, {0, 1}, {E4, 1}, {C5, 1}, {B4, 1},
    {A4, 4}, {0, 8},
};

/* Grieg's In the Hall of the Mountain King (1875), in eighths, short and plucked as the strings play it, a little
   faster each time round until it is two and a half times as fast, then from the start again */
#define B3 24694
#define CS4 27718
#define D4 29366
#define F4 34923
#define FS4 36999
#define C4_ 26163
static const struct note king[] = {
    {B3, 1}, {CS4, 1}, {D4, 1}, {E4, 1}, {FS4, 1}, {D4, 1}, {FS4, 2},
    {F4, 1}, {CS4, 1}, {F4, 2}, {E4, 1}, {C4_, 1}, {E4, 2},
    {B3, 1}, {CS4, 1}, {D4, 1}, {E4, 1}, {FS4, 1}, {D4, 1}, {FS4, 1}, {B4, 1},
    {A4, 1}, {FS4, 1}, {D4, 1}, {FS4, 1}, {A4, 4},
};

/* the Minuet in G from Anna Magdalena Bach's notebook (1725), long called Bach's, now thought Petzold's: both its
   parts, in eighths */
#define G4 39200
#define FS5 73999
#define G5 78399
#define A5 88000
#define B5 98777
#define CS5 55437
static const struct note minuet[] = {
    {D5, 2}, {G4, 1}, {A4, 1}, {B4, 1}, {C5, 1}, {D5, 2}, {G4, 2}, {G4, 2},
    {E5, 2}, {C5, 1}, {D5, 1}, {E5, 1}, {FS5, 1}, {G5, 2}, {G4, 2}, {G4, 2},
    {C5, 2}, {D5, 1}, {C5, 1}, {B4, 1}, {A4, 1}, {B4, 2}, {C5, 1}, {B4, 1}, {A4, 1}, {G4, 1},
    {FS4, 2}, {G4, 1}, {A4, 1}, {B4, 1}, {G4, 1}, {A4, 6},
    {D5, 2}, {G4, 1}, {A4, 1}, {B4, 1}, {C5, 1}, {D5, 2}, {G4, 2}, {G4, 2},
    {E5, 2}, {C5, 1}, {D5, 1}, {E5, 1}, {FS5, 1}, {G5, 2}, {G4, 2}, {G4, 2},
    {C5, 2}, {D5, 1}, {C5, 1}, {B4, 1}, {A4, 1}, {B4, 2}, {C5, 1}, {B4, 1}, {A4, 1}, {G4, 1},
    {A4, 2}, {B4, 1}, {A4, 1}, {G4, 1}, {FS4, 1}, {G4, 6},
    {B5, 2}, {G5, 1}, {A5, 1}, {B5, 1}, {G5, 1}, {A5, 2}, {D5, 1}, {E5, 1}, {FS5, 1}, {D5, 1},
    {G5, 2}, {E5, 1}, {FS5, 1}, {G5, 1}, {D5, 1}, {CS5, 2}, {B4, 1}, {CS5, 1}, {A4, 2},
    {A4, 1}, {B4, 1}, {CS5, 1}, {D5, 1}, {E5, 1}, {FS5, 1}, {G5, 2}, {FS5, 2}, {E5, 2},
    {FS5, 2}, {A4, 2}, {CS5, 2}, {D5, 6},
    {D5, 2}, {G4, 1}, {FS4, 1}, {G4, 2}, {E5, 2}, {G4, 1}, {FS4, 1}, {G4, 2},
    {D5, 2}, {C5, 2}, {B4, 2}, {A4, 1}, {G4, 1}, {FS4, 1}, {G4, 1}, {A4, 2},
    {D4, 1}, {E4, 1}, {FS4, 1}, {G4, 1}, {A4, 1}, {B4, 1}, {C5, 2}, {B4, 2}, {A4, 2},
    {B4, 1}, {D5, 1}, {G4, 2}, {FS4, 2}, {G4, 6}, {0, 6},
};

/* Pachelbel's Canon in D (about 1680), in parts sounding together: the ground bass a half note to a chord, its eight
   chords held over it in three voices, and over them, from the second time round, the first violin's two lines */
#define D2 7342
#define FS2 9250
#define G2 9800
#define A2 11000
#define B2 12347
#define D3 14683
#define A3 22000
static const struct note canon_bass[] = {
    {D3, 4}, {A2, 4}, {B2, 4}, {FS2, 4}, {G2, 4}, {D2, 4}, {G2, 4}, {A2, 4},
};
/* the chords, D A Bm F#m G D G A, their upper notes from the bottom */
static const struct note canon_low[] = {
    {D4, 4}, {CS4, 4}, {B3, 4}, {CS4, 4}, {B3, 4}, {A3, 4}, {B3, 4}, {CS4, 4},
};
static const struct note canon_mid[] = {
    {FS4, 4}, {E4, 4}, {D4, 4}, {FS4, 4}, {D4, 4}, {D4, 4}, {D4, 4}, {E4, 4},
};
static const struct note canon_high[] = {
    {A4, 4}, {A4, 4}, {FS4, 4}, {A4, 4}, {G4, 4}, {FS4, 4}, {G4, 4}, {A4, 4},
};
static const struct note canon_violin[] = {
    {0, 32},
    {FS5, 4}, {E5, 4}, {D5, 4}, {CS5, 4}, {B4, 4}, {A4, 4}, {B4, 4}, {CS5, 4},
    {D5, 4}, {CS5, 4}, {B4, 4}, {A4, 4}, {G4, 4}, {FS4, 4}, {G4, 4}, {E4, 4},
};

/* a part: its notes, which go round on their own, and how loud, in 1/16s of the tune's level */
struct part { const struct note *notes; int count, loud; };
#define PART(n, l) {n, (int)(sizeof n / sizeof n[0]), l}
#define MAX_PARTS 5

static const struct tune {
    const char *name;
    struct part parts[MAX_PARTS];
    int unit_ms;   /* a length of 1 */
    int gate;      /* the part of each note that sounds, in 1/8s */
    int faster;    /* each time the first part goes round, the unit this many percent shorter, down to 40% of unit_ms */
} tunes[] = {
    {"Fur Elise, PC speaker", {PART(elise, 16)}, 150, 7, 0},
    {"Mountain King, PC speaker", {PART(king, 16)}, 200, 4, 8},
    {"Minuet in G, PC speaker", {PART(minuet, 16)}, 200, 6, 0},
    {"Canon in D, chords", {PART(canon_bass, 7), PART(canon_low, 4), PART(canon_mid, 4), PART(canon_high, 4),
                            PART(canon_violin, 9)}, 200, 7, 0},
};
#define TUNES (int)(sizeof tunes / sizeof tunes[0])
static const struct tune *tune;
static int unit;   /* in samples */
static struct voice {
    int note;
    unsigned int phase, step, left, len;   /* left: samples to the end of the note, of len */
} voices[MAX_PARTS];

static void play(const struct tune *t) {
    tune = t;
    unit = RATE * t->unit_ms / 1000;
    for (int p = 0; p < MAX_PARTS; p++) {
        voices[p].note = t->parts[p].count - 1;
        voices[p].left = 0;
    }
}

static void next_note(int p) {
    const struct part *pt = &tune->parts[p];
    struct voice *v = &voices[p];
    if (++v->note == pt->count) {
        v->note = 0;
        if (p == 0 && tune->faster) {
            unit = unit * (100 - tune->faster) / 100;
            if (unit < RATE * tune->unit_ms * 4 / 10000) unit = RATE * tune->unit_ms / 1000;
        }
    }
    v->step = (unsigned int)((unsigned long)pt->notes[v->note].f * (1ul << 32) / (RATE * 100ul));
    v->len = v->left = (unsigned int)(pt->notes[v->note].len * unit);
}

static int music_sample(int a) {
    int s = 0;
    for (int p = 0; p < MAX_PARTS && tune->parts[p].count; p++) {
        struct voice *v = &voices[p];
        if (!v->left) next_note(p);
        v->left--;
        /* each note sounds for gate/8 of its length, and never its last 20 ms, so that repeated notes are heard
           apart */
        if (!tune->parts[p].notes[v->note].f || v->left < RATE / 50 || v->len - v->left > v->len / 8 * (unsigned)tune->gate)
            continue;
        v->phase += v->step;
        int x = a * tune->parts[p].loud / 16;
        s += v->phase >> 31 ? x : -x;
    }
    return s;
}

/* the effects, made at start: the laser a square wave falling from 1500 Hz to 200 Hz, fading, 0.3 s; the coin
   B5 then E6, a square wave fading, 0.4 s */
static unsigned char laser_data[11025 * 3 / 10];
static short coin_data[22050 * 4 / 10];
static const struct audio_sound laser = {laser_data, (int)sizeof laser_data, 11025, 8, 0};
static const struct audio_sound coin = {coin_data, (int)(sizeof coin_data / 2), 22050, 16, 0};

/* each a band-limited square: its odd harmonics up to 0.45 of its rate, so that it holds no tones its rate
   cannot (a plain +/- square made at 11025 Hz folds its upper harmonics back down as a gritty noise) */
static float square_(unsigned int ph, int f, int rate) {
    float x = 0;
    for (int k = 1; k * f < rate * 45 / 100; k += 2)
        x += sin_(6.28318531f * (float)((unsigned int)(ph * (unsigned int)k)) / 4294967296.0f) / (float)k;
    return x * 1.2732395f;   /* 4/pi: a square of height 1 */
}

static void make_effects(void) {
    unsigned int ph = 0;
    int n = (int)sizeof laser_data;
    for (int i = 0; i < n; i++) {
        int f = 1500 - 1300 * i / n;
        ph += (unsigned int)((unsigned long)f * (1ul << 32) / 11025);
        float a = 30.0f * (float)(n - i) / (float)n;
        laser_data[i] = (unsigned char)(128 + (int)(a * square_(ph, f, 11025)));
    }
    ph = 0;
    n = (int)(sizeof coin_data / 2);
    for (int i = 0; i < n; i++) {
        int f = i < 22050 / 12 ? 988 : 1319;
        ph += (unsigned int)((unsigned long)f * (1ul << 32) / 22050);
        float a = 8000.0f * (float)(n - i) / (float)n;
        coin_data[i] = (short)(a * square_(ph, f, 22050));
    }
}

static void set_step(void) { step = (unsigned int)((unsigned long)freq * TABLE * 65536 / RATE); }

static void put(int x, int y, const char *s, unsigned int fg) {
    for (; *s; s++, x += 16)
        text_char(fb, width, x, y, (unsigned char)*s, fg, 0xff000000u, 2, 0);
}

static char *num(char *p, unsigned long v) {
    char t[20];
    int n = 0;
    do t[n++] = '0' + v % 10; while (v /= 10);
    while (n) *p++ = t[--n];
    *p = 0;
    return p;
}

static void draw(const struct core *c) {
    for (int i = 0; i < c->width * c->height; i++)
        fb[i] = 0xff000000u;
    char line[40], *p;
    put(32, 32, "Sound Test", 0xffffffffu);
    if (music) {
        put(32, 96, tune->name, 0xffc0c0c0u);
    } else {
        p = num(line, (unsigned long)freq);
        *p++ = ' '; *p++ = 'H'; *p++ = 'z'; *p = 0;
        put(32, 96, line, 0xffc0c0c0u);
    }
    p = line;
    *p++ = 'l'; *p++ = 'e'; *p++ = 'v'; *p++ = 'e'; *p++ = 'l'; *p++ = ' ';
    num(p, (unsigned long)level);
    put(32, 128, line, 0xffc0c0c0u);
    put(32, 160, on ? "on" : "off", on ? 0xff80ff80u : 0xff808080u);
    put(32, 384, "A on/off  B tone or a tune", 0xff808080u);
    put(32, 416, "Up/Down level", 0xff808080u);
    put(32, 448, "Left/Right octave", 0xff808080u);
    put(32, 480, "X laser  Y coin (mixer)", 0xff808080u);
}

static void start(const struct core *c, unsigned int seed) {
    (void)seed;
    fb = c->fb;
    width = c->width;
    for (int i = 0; i < TABLE; i++)
        sine[i] = (short)(32767.0f * sin_(6.28318531f * i / TABLE));
    set_step();
    make_effects();
    written = 0;
    dirty = 1;
}

static void frame(const struct core *c, unsigned int held, unsigned int pressed, unsigned long deadline) {
    (void)held;
    (void)deadline;
    if (pressed & BTN_A) on = !on, dirty = 1;
    if (pressed & BTN_B) {
        music = (music + 1) % (TUNES + 1);
        if (music) play(&tunes[music - 1]);
        dirty = 1;
    }
    if ((pressed & BTN_UP) && level < 8) level++, dirty = 1;
    if ((pressed & BTN_DOWN) && level > 0) level--, dirty = 1;
    if ((pressed & BTN_RIGHT) && freq < 7040) freq *= 2, set_step(), dirty = 1;
    if ((pressed & BTN_LEFT) && freq > 55) freq /= 2, set_step(), dirty = 1;
    /* at each level the effects peak about four times as high as the music */
    if (pressed & BTN_X) c->audio_play(&laser, 256 >> (8 - level));
    if (pressed & BTN_Y) c->audio_play(&coin, 256 >> (8 - level));
    if (dirty) draw(c), dirty = 0;

    static short buf[4096];
    int n = c->audio_room();
    if (n > 4096) n = 4096;
    int shift = 11 - level;
    for (int k = 0; k < n; k++) {
        int s = 0;
        if (on && level > 0) {
            if (music) {
                s = music_sample(32767 >> (shift + 1));   /* a square wave is louder than a sine at its peak */
            } else {
                s = sine[(phase >> 16) & (TABLE - 1)] >> shift;
                phase += step;
            }
        }
        buf[k] = (short)s;
    }
    written += (unsigned long)c->audio_write(buf, n);
}

static void report(const struct core *c) {
    c->print("Sound Test: ");
    c->print_dec(written);
    c->print(" samples written\r\n");
    written = 0;
}

const struct app app_sound = {
    .name = "Sound Test",
    .frame_hz = 60,
    .start = start,
    .frame = frame,
    .report = report,
};

APP_HEADER(app_sound)
