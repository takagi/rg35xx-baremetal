#ifndef TEXT_H
#define TEXT_H

/* One character of the 8x16 font (code page 437) at pixel (x, y) of a framebuffer whose rows are stride
   pixels apart, each font pixel drawn as a scale x scale square.

   With nine set, the character is 9 dots wide as in VGA text mode: the hardware added a ninth column, blank so
   that letters such as m and W keep a gap, but a copy of the eighth for the line pieces 0xc0-0xdf so that they
   join up. Otherwise it is the bare 8 dots. */
void text_char(volatile unsigned int *fb, int stride, int x, int y, unsigned char c,
               unsigned int fg, unsigned int bg, int scale, int nine);

#endif
