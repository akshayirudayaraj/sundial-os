#include "fb.h"

#include "memlayout.h"
#include "types.h"
#include "mbox.h"
#include "printf.h"
#include "mm.h"

// 35 words used, rounded up to 3 cache lines (192 bytes).
static volatile uint32 MBOX_BUF_ATTR mbox_buf[48];
_Static_assert(sizeof(mbox_buf) % MBOX_BUF_ALIGN == 0, "mbox_buf must fill whole cache lines");

// The screen as fb_init() found it. Kernel-only: user programs get a canvas
// of their own from get_canvas() instead.
static struct fb_info fb_info;

struct fb_info* fb_get_info(void) {
  return &fb_info;
}

int fb_init(void) {
  mbox_buf[0]  = 35 * 4;               // total size of this buffer, in bytes
  mbox_buf[1]  = MBOX_REQUEST;         // 0 == "this is a request"

  mbox_buf[2]  = MBOX_TAG_SET_PHYS_WH; // set the display resolution
  mbox_buf[3]  = 8;                    // value buffer is 2 x uint32
  mbox_buf[4]  = 0;
  mbox_buf[5]  = FB_WIDTH;
  mbox_buf[6]  = FB_HEIGHT;

  mbox_buf[7]  = MBOX_TAG_SET_VIRT_WH; // set the in-memory buffer size
  mbox_buf[8]  = 8;                    // (twice the height: the compositor flips halves)
  mbox_buf[9]  = 0;
  mbox_buf[10] = FB_WIDTH;
  mbox_buf[11] = FB_HEIGHT * 2;

  mbox_buf[12] = MBOX_TAG_SET_VIRT_OFFS;  // no panning
  mbox_buf[13] = 8;
  mbox_buf[14] = 0;
  mbox_buf[15] = 0;                    // x offset
  mbox_buf[16] = 0;                    // y offset

  mbox_buf[17] = MBOX_TAG_SET_DEPTH;
  mbox_buf[18] = 4;
  mbox_buf[19] = 0;
  mbox_buf[20] = FB_DEPTH;             // 32 bits per pixel

  mbox_buf[21] = MBOX_TAG_SET_PIX_ORDER;
  mbox_buf[22] = 4;
  mbox_buf[23] = 0;
  mbox_buf[24] = 1;                    // 1 == RGB

  mbox_buf[25] = MBOX_TAG_GET_FB;      // allocate the framebuffer
  mbox_buf[26] = 8;
  mbox_buf[27] = 0;
  mbox_buf[28] = 4096;                 // request 4 KiB alignment;
  mbox_buf[29] = 0;                    // ...the GPU replaces [28] with the bus address
                                       //    and [29] with the size in bytes

  mbox_buf[30] = MBOX_TAG_GET_PITCH;   // ask how many bytes a row takes
  mbox_buf[31] = 4;
  mbox_buf[32] = 0;
  mbox_buf[33] = 0;                    // ...the GPU replaces [33] with the pitch

  mbox_buf[34] = MBOX_TAG_LAST;        // end of tag list

  struct fb_info* fb = &fb_info;

  if (!mbox_call(mbox_buf)) {
    *fb = (struct fb_info){0};
    fb->pixels = nullptr;
    return 0;  
  }

  fb->pixels = (uint32*) (uintptr_t) KERNEL_PHYS_TO_VIRT(MBOX_BUS_TO_PHYS(mbox_buf[28]));
  fb->pitch = mbox_buf[33];
  fb->pitch_w = fb->pitch / 4;
  fb->width = mbox_buf[5];
  fb->height = mbox_buf[6];
  fb->depth = mbox_buf[20];

  memzero(fb->pixels, fb->height * 2 * fb->pitch);

  return 1;
}