#ifndef _U_VTERM_H
#define _U_VTERM_H

#include "u_fb.h"

// A text console drawn on a canvas. Callers only ever print text; the
// terminal keeps track of where on the canvas the next character goes.
// Every function takes the terminal it acts on, so several can coexist.
typedef struct term {
  struct canvas* canvas;  // where the text is drawn

  // dimensions, in character cells
  int cols;
  int rows;

  // cursor position, in character cells; (0, 0) is the top left
  int cursor_col;
  int cursor_row;

  // text size and format
  int scale;    // each font pixel is drawn as a scale x scale block
  uint32 fg;    // text color
  uint32 bg;    // background color
} term_t;

// Size of one character cell at scale 1, in pixels: the 8x8 glyph plus one
// pixel of space to its right and two below.
#define TERM_CELL_W 9
#define TERM_CELL_H 10

// Set up `t` to cover all of `canvas`, clear it to `bg`, and put the cursor
// in the top left corner.
void term_init(term_t* t, struct canvas* canvas, int scale, uint32 fg, uint32 bg);

// Clear the whole terminal to its background color and home the cursor.
void term_clear(term_t* t);

// Write one character at the cursor and advance it. '\n' moves to the start
// of the next line, '\r' to the start of the current line, and '\b' erases
// the cell before the cursor (backing onto the previous row if needed). A
// character that would run past the right edge wraps onto the next line,
// and a new line past the bottom scrolls the text up.
void term_putc(term_t* t, char c);

void term_puts(term_t* t, const char* s);

// printf onto the terminal. Output longer than 256 bytes is cut short.
void term_printf(term_t* t, const char* fmt, ...);

#endif  // _U_VTERM_H
