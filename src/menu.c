#include "menu.h"
#include "text.h"
#include "build_id.h"   /* BUILD_ID, written by build.sh */

typedef unsigned int uint32_t;

/* the 8x16 font drawn at twice its size: 16x32, about 3.5mm high on this 3.5 inch 640x480 screen */
#define SCALE 2
#define CW    (9 * SCALE)   /* 9 dots wide, as VGA text mode showed the font */
#define CH    (16 * SCALE)
#define PAD   24
#define COLS  30    /* at most: names up to 27 characters, after the cursor and before the scroll arrows: 588 of the
                       640 pixels across */
#define MIN_COLS 16 /* at least, however short the names: room for the heading and, beside it, the build */
#define ROWS  7     /* names shown at once under the heading, the list scrolling past them: 336 of the 480 pixels
                       down */

#define BG     0xff101418u
#define BORDER 0xff6b7a72u
#define TEXT   0xffe8eee9u
#define HILITE 0xffe0a13au
#define CURSOR 0x10   /* the triangle, as in code page 437 */
#define MORE_UP   0x1e   /* code page 437's up and down triangles: more names above or below */
#define MORE_DOWN 0x1f

static const char *const *names;
static int nitems;

static volatile uint32_t *fb;
static int fb_w, cursor, first, rows, cols, x0, y0;   /* first: the name on the top row */
static int show_build;

static void fill(int x, int y, int w, int h, uint32_t c) {
    for (int j = y; j < y + h; j++) {
        volatile uint32_t *row = fb + j * fb_w;
        for (int i = x; i < x + w; i++) row[i] = c;
    }
}

static void draw_char(int x, int y, unsigned char c, uint32_t fg, uint32_t bg) {
    text_char(fb, fb_w, x, y, c, fg, bg, SCALE, 1);
}

/* at most n characters of s, the rest of the n blank, so a shorter name clears a longer one scrolled past */
static void draw_text(int x, int y, const char *s, int n, uint32_t fg) {
    for (int k = 0; k < n; k++, x += CW) draw_char(x, y, *s ? (unsigned char)*s++ : ' ', fg, BG);
}

/* which build is on the card, right of the heading at the font's own size, or blanks where it was */
static void draw_build(void) {
    static const char id[] = "build " BUILD_ID;
    /* on the heading's baseline: the font's letters stand on row 11 */
    int y = y0 + PAD + 12 * (SCALE - 1), end = x0 + PAD + cols * CW;
    for (int k = 0, x = x0 + PAD + 5 * CW; x + 9 <= end; x += 9, k += id[k] != 0)
        text_char(fb, fb_w, x, y, show_build && id[k] ? (unsigned char)id[k] : ' ', BORDER, BG, 1, 1);
}

static void draw_items(void) {
    /* keep the cursor in view, scrolling no further than it has to */
    if (cursor < first) first = cursor;
    if (cursor >= first + rows) first = cursor - rows + 1;
    for (int r = 0; r < rows; r++) {
        int k = first + r, y = y0 + PAD + CH * (r + 2);
        draw_char(x0 + PAD, y, k == cursor ? CURSOR : ' ', HILITE, BG);
        draw_text(x0 + PAD + 2 * CW, y, names[k], cols - 3, k == cursor ? HILITE : TEXT);
        unsigned char more = r == 0 && first > 0 ? MORE_UP : r == rows - 1 && first + rows < nitems ? MORE_DOWN : ' ';
        draw_char(x0 + PAD + (cols - 1) * CW, y, more, BORDER, BG);
    }
}

void menu_open(volatile unsigned int *framebuffer, int width, int height, const char *const *item_names, int count,
               int current) {
    fb = framebuffer;
    fb_w = width;
    names = item_names;
    nitems = count;
    cursor = current;
    rows = nitems < ROWS ? nitems : ROWS;
    first = 0;
    /* as wide as the longest name needs, between MIN_COLS and COLS; a longer name is cut */
    cols = MIN_COLS;
    for (int k = 0; k < nitems; k++) {
        int n = 0;
        while (names[k][n]) n++;
        if (n + 3 > cols) cols = n + 3 > COLS ? COLS : n + 3;
    }
    int w = CW * cols + 2 * PAD, h = CH * (rows + 2) + 2 * PAD;
    x0 = (width - w) / 2;
    y0 = (height - h) / 2;
    fill(x0 - 2, y0 - 2, w + 4, h + 4, BORDER);
    fill(x0, y0, w, h, BG);
    draw_text(x0 + PAD, y0 + PAD, "MENU", 4, TEXT);
    show_build = 0;
    draw_items();
}

int menu_update(unsigned int edges) {
    if (edges & MENU_BACK) return MENU_CLOSED;
    if (((edges & MENU_INFO) != 0) != show_build) {   /* Select pressed or let go */
        show_build = !show_build;
        draw_build();
    }
    if (edges & (MENU_UP | MENU_DOWN)) {
        cursor = (cursor + ((edges & MENU_UP) ? nitems - 1 : 1)) % nitems;
        draw_items();
    }
    if (edges & MENU_OK) return cursor;
    return MENU_OPEN;
}
