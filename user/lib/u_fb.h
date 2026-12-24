#ifndef _U_FB_H
#define _U_FB_H

#include "u_types.h"


// A rectangle of pixels to draw on. The kernel hands each process its own
// (see get_canvas). Keep in sync with kernel/drivers/fb.h by hand.
struct canvas {
  uint32* pixels;   // top-left pixel
  uint32  width;    // in pixels
  uint32  height;   // in pixels
  uint32  stride;   // pixels from the start of one row to the start of the next
  volatile uint32 changed;
} __attribute__((aligned(8)));

// The kernel and user programs share this struct through memory, so both
// copies must have exactly this layout: an 8-byte pointer then four 4-byte
// fields, 8-byte aligned (a misaligned access faults with class 0x25).
_Static_assert(sizeof(struct canvas) == 24, "struct canvas layout changed");
_Static_assert(_Alignof(struct canvas) == 8, "struct canvas must be 8-byte aligned");

// Pixels are 0xAABBGGRR; alpha is always 0xFF.
#define RGB(r, g, b) \
  (0xFF000000u | ((uint32) (b) << 16) | ((uint32) (g) << 8) | (uint32) (r))

#define COLOR_BLACK  RGB(0x00, 0x00, 0x00)
#define COLOR_WHITE  RGB(0xFF, 0xFF, 0xFF)
#define COLOR_RED    RGB(0xFF, 0x00, 0x00)
#define COLOR_GREEN  RGB(0x00, 0xFF, 0x00)
#define COLOR_BLUE   RGB(0x00, 0x00, 0xFF)
#define COLOR_YELLOW RGB(0xFF, 0xFF, 0x00)
#define COLOR_ORANGE RGB(0xFF, 0xA5, 0x00)
#define COLOR_GRAY   RGB(0x80, 0x80, 0x80)


// Set one pixel. (x, y) must be on the canvas.
void fb_set_pixel(struct canvas* c, uint32 x, uint32 y, uint32 color);

// Fill a w x h rectangle with its top-left corner at (x, y). Parts that fall
// off the canvas are clipped.
void fb_fill_rect(struct canvas* c, int x, int y, int w, int h, uint32 color);

void draw_char(struct canvas* c, int x, int y, char ch, uint32 color, int scale);

void draw_string(struct canvas *c, int x, int y, char* s, uint32 color, int scale);

#endif  // _U_FB_H
