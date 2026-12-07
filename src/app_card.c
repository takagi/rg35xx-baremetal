/* SD Card: the card's partitions from its GPT, read through the core's card_read, and the save area's size.
   A writes 1 MB of a pattern at the end of the save area, reads it back and compares, timing both. Saves fill
   the area from its start, so the end is the last part they reach, and what was there is read first
   and written back after. */
#include "core.h"
#include "text.h"

#define W 640
#define H 480
#define COLS 35
#define ROWS 14
#define SECTOR 512
#define TEST_SECTORS 2048   /* 1 MB */

static unsigned int screen[W * H];
static char lines[ROWS][COLS + 1];
static int nlines, dirty;

static unsigned int out_words[TEST_SECTORS * SECTOR / 4], in_words[TEST_SECTORS * SECTOR / 4],
    kept_words[TEST_SECTORS * SECTOR / 4];
static unsigned int seed_;

static void add(const char *s) {
    if (nlines == ROWS) return;
    int k = 0;
    while (s[k] && k < COLS) { lines[nlines][k] = s[k]; k++; }
    lines[nlines][k] = 0;
    nlines++;
    dirty = 1;
}

/* a line built from parts: text, then numbers */
static char *put_str(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *put_dec(char *p, unsigned long v) {
    char t[21];
    int n = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) *p++ = t[--n];
    *p = 0;
    return p;
}

static unsigned int le32(const unsigned char *p) {
    return p[0] | (unsigned)p[1] << 8 | (unsigned)p[2] << 16 | (unsigned)p[3] << 24;
}
static unsigned long le64(const unsigned char *p) { return le32(p) | (unsigned long)le32(p + 4) << 32; }

static void list_partitions(const struct core *c) {
    static unsigned int sec[SECTOR / 4];
    const unsigned char *b = (const unsigned char *)sec;
    char line[64];
    if (c->card_read(1, 1, sec)) { add("card did not answer"); return; }
    if (le32(b) != 0x20494645u) { add("no GPT on the card"); return; }   /* "EFI " */
    unsigned long entries = le64(b + 72), card = le64(b + 32) + 1;
    unsigned int count = le32(b + 80), size = le32(b + 84);
    char *p = put_str(line, "card ");
    p = put_dec(p, card / 2048 / 1024); put_str(p, " GB, partitions:");
    add(line);
    if (size < 128 || size > SECTOR || count > 128) { add("GPT entries not understood"); return; }
    for (unsigned int k = 0; k < count; k++) {
        if (k % (SECTOR / size) == 0 && c->card_read(entries + k / (SECTOR / size), 1, sec)) { add("read failed"); return; }
        const unsigned char *e = b + k % (SECTOR / size) * size;
        unsigned long first = le64(e + 32), last = le64(e + 40);
        if (!first) continue;
        p = put_dec(line, k + 1);
        p = put_str(p, " ");
        for (int j = 0; j < 14 && e[56 + 2 * j]; j++) *p++ = (char)e[56 + 2 * j];
        while (p < line + 17) *p++ = ' ';
        p = put_dec(p, (last - first + 1) / 2048);
        put_str(p, " MB");
        add(line);
    }
}

static void start(const struct core *c, unsigned int seed) {
    char line[64];
    seed_ = seed;
    nlines = 0;
    list_partitions(c);
    if (c->save_sectors) {
        char *p = put_str(line, "save area ");
        p = put_dec(p, c->save_sectors / 2048);
        put_str(p, " MB, end of boot");
        add(line);
        add("A: write 1 MB at its end, read back");
    } else {
        add("no save area");
    }
}

/* MB/s to one decimal for n bytes over dt ticks */
static char *put_rate(char *p, const struct core *c, unsigned long bytes, unsigned long dt) {
    unsigned long tenths = dt ? bytes * 10UL * c->timer_freq / dt / (1024 * 1024) : 0;
    p = put_dec(p, tenths / 10);
    p = put_str(p, ".");
    p = put_dec(p, tenths % 10);
    return put_str(p, " MB/s");
}

static void test(const struct core *c) {
    char line[64], *p;
    unsigned int x = seed_ | 1;
    for (int k = 0; k < TEST_SECTORS * SECTOR / 4; k++) {
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
        out_words[k] = x;
        in_words[k] = 0;
    }
    seed_ = x;
    nlines = nlines > ROWS - 3 ? ROWS - 3 : nlines;
    unsigned long at = c->save_sectors - TEST_SECTORS;
    if (c->save_read(at, TEST_SECTORS, kept_words)) { add("read failed (see the UART)"); return; }
    unsigned long t0 = c->ticks();
    int wrote = c->save_write(at, TEST_SECTORS, out_words) == 0;
    unsigned long t1 = c->ticks();
    int read = wrote && c->save_read(at, TEST_SECTORS, in_words) == 0;
    unsigned long t2 = c->ticks();
    if (c->save_write(at, TEST_SECTORS, kept_words)) add("COULD NOT PUT BACK what was there");
    if (!wrote) { add("write failed (see the UART)"); return; }
    if (!read) { add("read failed (see the UART)"); return; }
    p = put_str(line, "write ");
    p = put_rate(p, c, TEST_SECTORS * SECTOR, t1 - t0);
    p = put_str(p, ", read ");
    put_rate(p, c, TEST_SECTORS * SECTOR, t2 - t1);
    add(line);
    for (int k = 0; k < TEST_SECTORS * SECTOR / 4; k++)
        if (in_words[k] != out_words[k]) {
            p = put_str(line, "MISMATCH at byte ");
            put_dec(p, (unsigned long)k * 4);
            add(line);
            return;
        }
    add("read back the same, all 1 MB");
    c->print("card test: "); c->print(lines[nlines - 2]); c->print(", same\r\n");
}

static void render(void) {
    for (int k = 0; k < W * H; k++) screen[k] = 0xff000000u;
    for (int r = 0; r < nlines; r++)
        for (int k = 0; lines[r][k]; k++)
            text_char(screen, W, 4 + 18 * k, 8 + 34 * r, (unsigned char)lines[r][k], 0xffe0e0e0u, 0xff000000u, 2, 1);
    dirty = 0;
}

static void row(int y, unsigned int *out, int part) {
    (void)part;
    for (int x = 0; x < W; x++) out[x] = screen[y * W + x];
}

static void frame(const struct core *c, unsigned int held, unsigned int pressed, unsigned long deadline) {
    (void)held;
    (void)deadline;
    if ((pressed & BTN_A) && c->save_sectors) {
        add("testing...");
        render();
        c->draw_rows(row);
        nlines--;
        test(c);
    }
    if (dirty) render();
    c->draw_rows(row);
}

const struct app app_card = {
    .name = "SD Card",
    .frame_hz = 10,
    .start = start,
    .frame = frame,
};

APP_HEADER(app_card)
