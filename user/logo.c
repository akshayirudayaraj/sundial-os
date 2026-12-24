#include "u_common.h"
#include "u_fb.h"

/* logo.c - draw the Sundial OS logo: a brass garden sundial seen from above.
 *
 * Hour lines fan out from the root of the gnomon, near the south edge of the
 * plate, to a ring of Roman numerals (drawn with straight strokes, since
 * I, V and X are nothing but lines). The gnomon points north to XII and casts
 * its shadow toward III.
 *
 * Everything is placed relative to the canvas size, so the logo works at
 * 640x480 and 1280x720 alike. All math is integer: angles come from a sin
 * table scaled by 1000, in 15-degree steps counterclockwise from east.
 */

#define BACKGROUND   RGB(0x14, 0x1B, 0x3C)
#define BRASS        RGB(0xD4, 0xA5, 0x4A)
#define BRASS_DARK   RGB(0x8C, 0x63, 0x1E)
#define INK          RGB(0x3B, 0x2A, 0x12)
#define SHADOW       RGB(0x7A, 0x55, 0x1C)
#define GNOMON       RGB(0x5C, 0x3D, 0x12)
#define GNOMON_EDGE  RGB(0xF0, 0xCF, 0x85)

// sin of 0, 15, ..., 345 degrees, times 1000
static const int sin15[24] = {
  0, 259, 500, 707, 866, 966, 1000, 966, 866, 707, 500, 259,
  0, -259, -500, -707, -866, -966, -1000, -966, -866, -707, -500, -259,
};

static int sin_at(int i) { return sin15[((i % 24) + 24) % 24]; }
static int cos_at(int i) { return sin_at(i + 6); }

// Hour label for each fan line, from east (index 0, 6 PM) through north
// (index 6, noon) to west (index 12, 6 AM).
static const char* numerals[13] = {
  "VI", "V", "IV", "III", "II", "I", "XII", "XI", "X", "IX", "VIII", "VII", "VI",
};

static void plot(struct canvas* c, int x, int y, uint32 color) {
  if (x >= 0 && y >= 0 && x < (int) c->width && y < (int) c->height) {
    fb_set_pixel(c, x, y, color);
  }
}

static void fill_ellipse(struct canvas* c, int cx, int cy, int rx, int ry, uint32 color) {
  int64 lim = (int64) rx * rx * ry * ry;
  for (int dy = -ry; dy <= ry; dy++) {
    for (int dx = -rx; dx <= rx; dx++) {
      if ((int64) dx * dx * ry * ry + (int64) dy * dy * rx * rx <= lim) {
        plot(c, cx + dx, cy + dy, color);
      }
    }
  }
}

static int edge(int ax, int ay, int bx, int by, int px, int py) {
  return (bx - ax) * (py - ay) - (by - ay) * (px - ax);
}

static void fill_triangle(struct canvas* c, int x0, int y0, int x1, int y1,
                          int x2, int y2, uint32 color) {
  int minx = x0 < x1 ? (x0 < x2 ? x0 : x2) : (x1 < x2 ? x1 : x2);
  int maxx = x0 > x1 ? (x0 > x2 ? x0 : x2) : (x1 > x2 ? x1 : x2);
  int miny = y0 < y1 ? (y0 < y2 ? y0 : y2) : (y1 < y2 ? y1 : y2);
  int maxy = y0 > y1 ? (y0 > y2 ? y0 : y2) : (y1 > y2 ? y1 : y2);

  for (int y = miny; y <= maxy; y++) {
    for (int x = minx; x <= maxx; x++) {
      int w0 = edge(x1, y1, x2, y2, x, y);
      int w1 = edge(x2, y2, x0, y0, x, y);
      int w2 = edge(x0, y0, x1, y1, x, y);
      // inside if all three agree in sign (either winding order)
      if ((w0 >= 0 && w1 >= 0 && w2 >= 0) || (w0 <= 0 && w1 <= 0 && w2 <= 0)) {
        plot(c, x, y, color);
      }
    }
  }
}

// Bresenham line, drawn with a square brush of side `t`.
static void thick_line(struct canvas* c, int x0, int y0, int x1, int y1, int t, uint32 color) {
  int dx = x1 > x0 ? x1 - x0 : x0 - x1;
  int dy = y1 > y0 ? y0 - y1 : y1 - y0;
  int sx = x0 < x1 ? 1 : -1;
  int sy = y0 < y1 ? 1 : -1;
  int err = dx + dy;

  for (;;) {
    fb_fill_rect(c, x0 - t / 2, y0 - t / 2, t, t, color);
    if (x0 == x1 && y0 == y1) {
      break;
    }
    int e2 = 2 * err;
    if (e2 >= dy) {
      err += dy;
      x0 += sx;
    }
    if (e2 <= dx) {
      err += dx;
      y0 += sy;
    }
  }
}

static void fill_circle(struct canvas* c, int cx, int cy, int r, uint32 color) {
  fill_ellipse(c, cx, cy, r, r, color);
}

static int inside(int x, int y, int cx, int cy, int r) {
  return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r;
}

// Walk from (x, y) along angle index i until leaving the circle (cx, cy, r);
// store the last point inside it.
static void ray_to_circle(int x, int y, int i, int cx, int cy, int r, int* ex, int* ey) {
  for (int s = 0;; s++) {
    int nx = x + s * cos_at(i) / 1000;
    int ny = y - s * sin_at(i) / 1000;
    if (!inside(nx, ny, cx, cy, r)) {
      return;
    }
    *ex = nx;
    *ey = ny;
  }
}

// Width of one Roman numeral letter of height `h`.
static int letter_w(char ch, int h) {
  return ch == 'I' ? h / 6 : h * 3 / 5;
}

// Draw a Roman numeral (I, V, X only) of height h centered on (cx, cy).
static void draw_numeral(struct canvas* c, const char* s, int cx, int cy, int h, int t, uint32 color) {
  int gap = h / 3;
  int total = 0;
  for (const char* p = s; *p; p++) {
    total += letter_w(*p, h) + (p[1] ? gap : 0);
  }

  int x = cx - total / 2;
  int top = cy - h / 2;
  int bot = top + h;
  for (const char* p = s; *p; p++) {
    int w = letter_w(*p, h);
    if (*p == 'I') {
      thick_line(c, x + w / 2, top, x + w / 2, bot, t, color);
    } else if (*p == 'V') {
      thick_line(c, x, top, x + w / 2, bot, t, color);
      thick_line(c, x + w, top, x + w / 2, bot, t, color);
    } else if (*p == 'X') {
      thick_line(c, x, top, x + w, bot, t, color);
      thick_line(c, x + w, top, x, bot, t, color);
    }
    x += w + gap;
  }
}

// The north star glyph (font slot 0x01), centered on (sx, sy) and sized to
// the dial of radius r. Its center pixel is column 4, row 3 of the 8x8 cell.
static void draw_north_star(struct canvas* c, int sx, int sy, int r) {
  int scale = r / 40 + 1;
  draw_char(c, sx - 9 * scale / 2, sy - 7 * scale / 2, '\x01', INK, scale);
}

static void draw_sundial(struct canvas* c, int cx, int cy, int r) {
  int t = r / 60 + 1;

  // plate: dark outer rim, brass numeral band, thin inner ring, brass face
  int r_band = r * 93 / 100;
  int r_face = r * 78 / 100;
  fill_circle(c, cx, cy, r, BRASS_DARK);
  fill_circle(c, cx, cy, r_band, BRASS);
  fill_circle(c, cx, cy, r_face, INK);
  fill_circle(c, cx, cy, r_face - t, BRASS);

  // The hour lines all start at the root of the gnomon, south of center.
  int rx = cx;
  int ry = cy + r * 30 / 100;
  int w = r / 14;

  // shadow toward III, drawn first so the lines show through it as grooves
  int sx = 0, sy = 0;
  ray_to_circle(rx, ry, 3, cx, cy, r_face - t, &sx, &sy);
  fill_triangle(c, rx - 2 * w, ry, rx + 2 * w, ry, sx, sy, SHADOW);

  for (int i = 0; i <= 12; i++) {
    int ex = rx, ey = ry;
    ray_to_circle(rx, ry, i, cx, cy, r_face - t, &ex, &ey);
    thick_line(c, rx, ry, ex, ey, i % 6 == 0 ? 2 * t : t, INK);

    // numeral where this hour line would cross the middle of the band
    int nx = rx, ny = ry;
    ray_to_circle(rx, ry, i, cx, cy, (r_face + r_band) / 2, &nx, &ny);
    draw_numeral(c, numerals[i], nx, ny, (r_band - r_face) * 6 / 10, t, INK);
  }

  // gnomon: a long bronze fin pointing north, lit along its west edge
  int gx = cx;
  int gy = cy - r_face * 85 / 100;
  fill_triangle(c, rx - w, ry, rx + w, ry, gx, gy, GNOMON);
  thick_line(c, rx - w, ry, gx, gy, t, GNOMON_EDGE);
  fill_circle(c, rx, ry, w * 3 / 2, GNOMON);

  draw_north_star(c, cx, cy + r * 58 / 100, r);
}

// The OS name, centered in the empty band below the dial.
static void draw_logo_text(struct canvas* c) {
  char* name = "Sundial OS";
  int scale = 4;

  int len = 0;
  while (name[len] != '\0') {
    len++;
  }

  // draw_string advances 8 * scale per character; each glyph is 8 * scale tall
  int text_w = len * 8 * scale;
  int text_h = 8 * scale;

  // center horizontally, and vertically in the space between the bottom of
  // the dial (see the draw_sundial call in main) and the bottom of the screen
  int dial_bottom = c->height * 5 / 12 + c->height * 3 / 8;
  int x = (c->width - text_w) / 2;
  int y = dial_bottom + (c->height - dial_bottom - text_h) / 2;

  draw_string(c, x, y, name, BRASS, scale);
}

int main(void) {
  struct canvas* c = init_canvas();

  if (c == nullptr) {
    printf("logo: no canvas; nothing to draw\r\n");
    for (;;) {
      yield();
    }
  }

  int w = c->width;
  int h = c->height;

  fb_fill_rect(c, 0, 0, w, h, BACKGROUND);
  draw_sundial(c, w / 2, h * 5 / 12, h * 3 / 8);

  draw_logo_text(c);

  printf("logo: drew Sundial OS logo at %dx%d\r\n", w, h);

  for (;;) {
    yield();
  }

  exit(0);
}
