#include "u_fb.h"

#include "u_common.h"
#include "font8x8.h"

// User programs cannot panic; report the failure and stop drawing forever.
#define CHECK(EXPR)                                       \
  do {                                                    \
    if (!(EXPR)) {                                        \
      printf("CHECK failed: %s (%s:%d)\r\n", #EXPR,       \
             __FILE__, __LINE__);                         \
      for (;;) {                                          \
        yield();                                          \
      }                                                   \
    }                                                     \
  } while (0)

void fb_set_pixel(struct canvas* c, uint32 x, uint32 y, uint32 color) {
  CHECK(x < c->width && y < c->height);
  c->pixels[y * c->stride + x] = color;
  c->changed = 2;
}

void fb_fill_rect(struct canvas* c, int x, int y, int w, int h, uint32 color) {
  int x0 = x < 0 ? 0 : x;
  int y0 = y < 0 ? 0 : y;
  int x1 = x + w > (int) c->width ? (int) c->width : x + w;
  int y1 = y + h > (int) c->height ? (int) c->height : y + h;

  for (int row = y0; row < y1; row++) {
    uint32* p = c->pixels + row * c->stride;
    for (int col = x0; col < x1; col++) {
      p[col] = color;
    }
  }

  c->changed = 2;
}

void draw_char(struct canvas* c, int x, int y, char ch, uint32 color, int scale) {
  if ((unsigned char)ch > 127) return;

  const char* char_bitmap = font8x8_basic[(unsigned char)ch];

  int char_width = 8;
  for (int i = 0; i < char_width; i++) { // number of rows
    int row = y + i * scale;
    int row_map = *char_bitmap;
    for (int j = 0; j < char_width; j++) { // number of cols = bits in char
      int col = x + j * scale;
      int filled = (row_map >> j) & 0b1;
      if (filled == 0b1) {
        fb_fill_rect(c, col, row, scale, scale, color);
      }
    }
    char_bitmap++;
  }
}

void draw_string(struct canvas* c, int x, int y, char* s, uint32 color, int scale) {
  int count = 0;
  int char_width = 8;
  while (*s != '\0') {
    draw_char(c, x + count * char_width * scale, y, *s, color, scale);
    count++;
    s++;
  }
}