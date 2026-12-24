#include "compositor.h"

#include "drivers/mbox.h"
#include "interrupts.h"
#include "limits.h"
#include "utils.h"
#include "drivers/fb.h"
#include "console.h"
#include "scheduling.h"
#include "debug.h"
#include "printf.h"
#include "drivers/timer.h"

#include <stdbool.h>

static volatile uint32 MBOX_BUF_ATTR mbox_flip_buf[16]; // one cache line
_Static_assert(sizeof(mbox_flip_buf) % MBOX_BUF_ALIGN == 0, "mbox_flip_buf must fill whole cache lines");
static bool top_half = false;
static int vsync_channel;
// Halves of the framebuffer that still need new borders. Starts at 2 to draw
// the first borders; the console sets it to 2 when the focus moves.
int border_redraws_left = 2;

#define COMPOSITOR_REPORT_FRAMES 300
#define BORDER_PX 2
#define BORDER_FOCUSED   0xFF00D7FFu  // bright gold (0xAABBGGRR)
#define BORDER_UNFOCUSED 0xFF404040u  // dark grey

static void fill_fb_rect(struct fb_info* fb, int x, int y, int w, int h, uint32 color) {
  for (int r = 0; r < h; r++) {
    uint32* row = fb->pixels + (y + r) * fb->pitch_w + x;
    for (int c = 0; c < w; c++) {
      row[c] = color;
    }
  }
}

static void draw_border(struct proc* p, struct fb_info* fb, int half_y) {
  uint32 color = (p->pid == foreground_pid) ? BORDER_FOCUSED : BORDER_UNFOCUSED;
  int x = p->shared_state->window.x - BORDER_PX;
  int y = half_y + p->shared_state->window.y - BORDER_PX;
  int w = p->shared_state->window.width + 2 * BORDER_PX;
  int h = p->shared_state->window.height + 2 * BORDER_PX;

  fill_fb_rect(fb, x, y, w, BORDER_PX, color);                          // top
  fill_fb_rect(fb, x, y + h - BORDER_PX, w, BORDER_PX, color);          // bottom
  fill_fb_rect(fb, x, y + BORDER_PX, BORDER_PX, h - 2 * BORDER_PX, color);          // left
  fill_fb_rect(fb, x + w - BORDER_PX, y + BORDER_PX, BORDER_PX, h - 2 * BORDER_PX, color);  // right
}

static void copy_window(struct proc* p, struct fb_info* fb, bool top) {
  const uint32* src = (const uint32*) p->shared_state->canvas_location;
  int w = p->shared_state->window.width;
  int h = p->shared_state->window.height;
  int half_y = top ? 0 : (int) fb->height;  

  for (int r = 0; r < h; r++) {
    const uint32* src_row = src + r * w;
    uint32* dst_row = fb->pixels + (half_y + p->shared_state->window.y + r) * fb->pitch_w + p->shared_state->window.x;
    memcpy(dst_row, src_row, w * sizeof(uint32));
  }
}

static void duplicate_across_halves(struct proc* p, struct fb_info* fb, bool top) {
  const uint32* src = (const uint32*) fb->pixels;
  int w = p->shared_state->window.width;
  int h = p->shared_state->window.height;
  int hidden_y = top ? 0 : (int) fb->height;  
  int visible_y = top ? (int) fb->height : 0;    

  for (int r = 0; r < h; r++) {
    const uint32* src_row = src + (visible_y + p->shared_state->window.y + r) * fb->pitch_w + p->shared_state->window.x;
    uint32* dst_row = fb->pixels + (hidden_y + p->shared_state->window.y + r) * fb->pitch_w + p->shared_state->window.x;
    memcpy(dst_row, src_row, w * sizeof(uint32));
  }
}

void compositor_erase_window(struct rect w) {
  struct fb_info* fb = fb_get_info();
  if (fb->pixels == nullptr) return;

  int x = w.x - BORDER_PX, y = w.y - BORDER_PX;
  int width = w.width + 2 * BORDER_PX, height = w.height + 2 * BORDER_PX;
  fill_fb_rect(fb, x, y, width, height, 0xFF000000u);                    // top half
  fill_fb_rect(fb, x, y + (int) fb->height, width, height, 0xFF000000u); // bottom half
}

void compositor_tick() {
  struct fb_info* fb = fb_get_info();
  if (fb->pixels == nullptr) {
    return; 
  }

  // Redraw the borders whenever the focus has moved since the last frame, no
  // matter which code moved it (Shift+Tab, a new keyboard reader, an exit).
  static int last_focus = -2;
  if (foreground_pid != last_focus) {
    last_focus = foreground_pid;
    border_redraws_left = 2;
  }

  uint64 start_ticks = get_cur_num_ticks();

  bool copied_canvas = false;
  bool redraw_borders = border_redraws_left > 0;
  int half_y = top_half ? 0 : (int) fb->height;

  for (int i = 0; i < N_PROC; i++) {
    struct proc* p = &proc_table[i];
    if (p->process_state == UNUSED) continue; // no shared state to read
    if (p->shared_state->canvas == nullptr) continue; 

    bool frame_ready = !p->waits_for_vsync ||
        (p->blocked_on == &vsync_channel && p->process_state == BLOCKED);
    if (p->shared_state->canvas->changed > 0 && frame_ready) {
      copy_window(p, fb, top_half);
      copied_canvas = true;
      p->shared_state->canvas->changed--;
    } else if (p->shared_state->canvas->changed > 0) {
      duplicate_across_halves(p, fb, top_half);
    }

    if (redraw_borders) draw_border(p, fb, half_y);
  }

  if (redraw_borders) border_redraws_left--;

  mbox_flip_buf[0] = 8 * 4;                    // 8 words in total
  mbox_flip_buf[1] = MBOX_REQUEST;
  mbox_flip_buf[2] = MBOX_TAG_SET_VIRT_OFFS;   // "pan the display to this offset"
  mbox_flip_buf[3] = 8;                        // two value words: x, y
  mbox_flip_buf[4] = 0;
  mbox_flip_buf[5] = 0;                        // x offset
  mbox_flip_buf[6] = top_half ? 0 : FB_HEIGHT; // y offset: which half the display should show
  mbox_flip_buf[7] = MBOX_TAG_LAST;

  // the framebuffer is non-cacheable, but pixel stores can still be on their
  // way to memory: wait for them before the GPU shows this half
  __asm__ volatile("dsb sy" : : : "memory");

  mbox_call(mbox_flip_buf);

  // time to copy the canvases and show the result, averaged over the frames
  // that copied at least one canvas
  static uint64 total_ticks = 0;
  static uint64 timed_frames = 0;
  if (copied_canvas) {
    total_ticks += get_cur_num_ticks() - start_ticks;
    timed_frames++;
  }
  if (timed_frames == COMPOSITOR_REPORT_FRAMES) {
    uint64 avg_us = total_ticks * 1000000 / timer_get_freq() / timed_frames;
    DEBUG(printf("compositor: %d us/frame\r\n", (int) avg_us));
    total_ticks = 0;
    timed_frames = 0;
  }

  wakeup(&vsync_channel);

  top_half = !top_half;
}

int wait_for_vsync() {
  cur_proc->waits_for_vsync = true;

  struct fb_info* fb = fb_get_info();
  if (fb->pixels == nullptr) {
    return 0; 
  }

  block(&vsync_channel);

  return 0;
}