#ifndef _COMPOSITOR_H
#define _COMPOSITOR_H

#include "proc.h"

// Set to 2 when the focus moves, to redraw borders in both halves.
extern int border_redraws_left;

void compositor_tick();
void compositor_erase_window(struct rect w);
int wait_for_vsync(void);

#endif // _COMPOSITOR_H