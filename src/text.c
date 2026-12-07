#include "text.h"
#include "font8x16.h"

void text_char(volatile unsigned int *fb, int stride, int x, int y, unsigned char c,
               unsigned int fg, unsigned int bg, int scale, int nine) {
    const unsigned char *g = font8x16[c];
    int dots = nine ? 9 : 8, joins = c >= 0xc0 && c <= 0xdf;
    for (int r = 0; r < 16; r++) {
        /* the ninth dot repeats the eighth (bit 0) for line pieces, and is blank for everything else */
        unsigned int bits = ((unsigned int)g[r] << 1) | (joins ? (g[r] & 1) : 0);
        for (int s = 0; s < scale; s++) {
            volatile unsigned int *row = fb + (y + r * scale + s) * stride + x;
            for (int b = 0; b < dots; b++) {
                unsigned int px = (bits & (0x100 >> b)) ? fg : bg;
                for (int t = 0; t < scale; t++) row[b * scale + t] = px;
            }
        }
    }
}
