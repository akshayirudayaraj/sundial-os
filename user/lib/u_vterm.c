#include "u_vterm.h"

#include "u_string.h"

// Longest single term_printf call, after formatting.
#define TERM_PRINTF_BUF 256

static int cell_w(term_t* t) { return TERM_CELL_W * t->scale; }
static int cell_h(term_t* t) { return TERM_CELL_H * t->scale; }

void term_init(term_t* t, struct canvas* canvas, int scale, uint32 fg, uint32 bg) {
  t->canvas = canvas;
  t->scale = scale;
  t->fg = fg;
  t->bg = bg;
  t->cols = canvas->width / cell_w(t);
  t->rows = canvas->height / cell_h(t);
  term_clear(t);
}

void term_clear(term_t* t) {
  fb_fill_rect(t->canvas, 0, 0, t->canvas->width, t->canvas->height, t->bg);
  t->cursor_col = 0;
  t->cursor_row = 0;
}

// Move every text row up by one, dropping the top row, and clear the bottom
// row to the background color. Rows are copied one pixel row at a time,
// since consecutive pixel rows are `stride` pixels apart, not `width`.
static void scroll(term_t* t) {
  struct canvas* c = t->canvas;
  int ch = cell_h(t);
  int text_h = t->rows * ch;  // pixel rows in use; any leftover below is left alone

  for (int y = ch; y < text_h; y++) {
    memcpy(c->pixels + (y - ch) * c->stride, c->pixels + y * c->stride,
           c->width * sizeof(uint32));
  }
  fb_fill_rect(c, 0, text_h - ch, c->width, ch, t->bg);
  c->changed = 2;
}

static void newline(term_t* t) {
  t->cursor_col = 0;
  t->cursor_row++;
  if (t->cursor_row >= t->rows) {
    scroll(t);
    t->cursor_row = t->rows - 1;
  }
}

void term_putc(term_t* t, char c) {
  if (c == '\n') {
    newline(t);
    return;
  }
  if (c == '\r') {
    t->cursor_col = 0;
    return;
  }
  if (c == '\b') {
    // Step back one cell (onto the previous row if this text wrapped) and
    // blank it. Never moves above the top row.
    if (t->cursor_col > 0) {
      t->cursor_col--;
    } else if (t->cursor_row > 0) {
      t->cursor_row--;
      t->cursor_col = t->cols - 1;
    } else {
      return;
    }
    fb_fill_rect(t->canvas, t->cursor_col * cell_w(t), t->cursor_row * cell_h(t),
                 cell_w(t), cell_h(t), t->bg);
    return;
  }

  if (t->cursor_col >= t->cols) {
    newline(t);
  }

  // Clear the whole cell first: draw_char only sets the glyph's own pixels.
  int x = t->cursor_col * cell_w(t);
  int y = t->cursor_row * cell_h(t);
  fb_fill_rect(t->canvas, x, y, cell_w(t), cell_h(t), t->bg);
  draw_char(t->canvas, x, y, c, t->fg, t->scale);

  t->cursor_col++;
}

void term_puts(term_t* t, const char* s) {
  while (*s != '\0') {
    term_putc(t, *s);
    s++;
  }
}

void term_printf(term_t* t, const char* fmt, ...) {
  char buf[TERM_PRINTF_BUF];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  term_puts(t, buf);
}
