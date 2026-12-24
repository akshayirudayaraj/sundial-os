#ifndef _FB_H
#define _FB_H

#include "types.h"

#define FB_HEIGHT 480
#define FB_WIDTH 640

#define FB_DEPTH 32

struct fb_info {
  uint32  width;    // visible width in pixels
  uint32  height;   // visible height in pixels
  uint32  pitch;    // bytes from the start of one row to the start of the next
  uint32  pitch_w;  // the same thing in units of uint32 (pitch / 4), for convenience
  uint32  depth;    // bits per pixel
  uint32* pixels;   // where to draw. NULL means "no framebuffer"
};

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

int fb_init(void);

// The screen fb_init() set up; pixels is NULL if there is no display.
struct fb_info* fb_get_info(void);

#endif // _FB_H