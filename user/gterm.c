// gterm.c - the graphical terminal emulator: a window that runs a shell.
//
// gterm has no commands and does no line editing; that is the shell's job.
// It only moves bytes: every keystroke from the keyboard goes into the
// shell's input pipe as soon as it arrives, and whatever comes out of the
// shell's output pipe is drawn on the canvas. It reads the keyboard through
// a console descriptor of its own (open_console()), not through descriptor
// 0, which may be a pipe from another terminal.

#include "u_common.h"
#include "u_fb.h"
#include "u_vterm.h"

#define TERM_FG RGB(0xE0, 0xE0, 0xE0)
#define TERM_BG RGB(0x10, 0x10, 0x18)

#define IO_CHUNK 64

static term_t term;

// ---------------------------------------------------------------------------
// Drawing the shell's output. Plain characters go to the text console. Of the
// ANSI escape sequences, we implement only the two that sterm_clear() sends
// (ESC [ 2 J: clear the screen, ESC [ H: cursor home) and ignore all others.
// The state lives across calls, since a sequence can be split between reads.

enum esc_state { ESC_NONE, ESC_START, ESC_CSI };

static enum esc_state esc_state = ESC_NONE;
static char esc_params[16];
static int esc_len = 0;

static void finish_csi(char final) {
  esc_params[esc_len] = '\0';
  if (final == 'J' && esc_len == 1 && esc_params[0] == '2') {
    term_clear(&term);
  } else if (final == 'H' && esc_len == 0) {
    term.cursor_col = 0;
    term.cursor_row = 0;
  }
  // anything else: ignored
}

static void emit_char(char c) {
  switch (esc_state) {
    case ESC_NONE:
      if (c == '\e') {
        esc_state = ESC_START;
      } else if (c == '\t') {
        // tab: advance to the next multiple of 8 columns
        do {
          term_putc(&term, ' ');
        } while (term.cursor_col % 8 != 0);
      } else {
        term_putc(&term, c);
      }
      break;

    case ESC_START:
      if (c == '[') {
        esc_state = ESC_CSI;
        esc_len = 0;
      } else {
        esc_state = ESC_NONE;  // a two-byte sequence we don't support
      }
      break;

    case ESC_CSI:
      if ((c >= '0' && c <= '9') || c == ';' || c == '?') {
        if (esc_len < (int)sizeof(esc_params) - 1) esc_params[esc_len++] = c;
      } else {
        // any other byte ends the sequence
        finish_csi(c);
        esc_state = ESC_NONE;
      }
      break;
  }
}

// ---------------------------------------------------------------------------

int main(void) {
  struct canvas* c = init_canvas();
  if (c == nullptr) {
    printf("gterm: no window available\r\n");
    return 1;
  }
  term_init(&term, c, 1, TERM_FG, TERM_BG);

  // A keyboard descriptor of our own, so that our window can have the focus.
  // We will never read descriptor 0, so close it.
  int kbd = open_console();
  if (kbd < 0) {
    printf("gterm: open_console failed\r\n");
    return 1;
  }
  close(STDIN);

  int pipe1_fds[2];
  int success_pipe1 = pipe(pipe1_fds);
  if (success_pipe1 < 0) return -1;

  int pipe2_fds[2];
  int success_pipe2 = pipe(pipe2_fds);
  if (success_pipe2 < 0) return -1;

  int to_sh = pipe1_fds[1];    
  int from_sh = pipe2_fds[0];
  
  int sh_read = pipe1_fds[0];
  int sh_write = pipe2_fds[1];
  
  int sh_pid = spawn("sh", sh_read, sh_write);

  close(sh_read);
  close(sh_write);

  if (sh_pid < 0) {
    term_puts(&term, "gterm: could not start the shell\n");
    return 1;
  }

  char buf[IO_CHUNK];
  for (;;) {
    bool idle = true;

    // Keyboard -> shell, as soon as keys arrive.
    int64 k = peek(kbd);
    if (k > 0) {
      int64 n = read(kbd, buf, k < IO_CHUNK ? (uint64)k : IO_CHUNK);
      if (n > 0 && write(to_sh, buf, (uint64)n) < 0) {
        // Nobody reads the shell's input pipe any more: the shell is gone,
        // even if a background program still holds its output pipe open.
        break;
      }
      idle = false;
    }

    // Shell -> screen.
    int64 o = peek(from_sh);
    if (o < 0) {
      break;  // end-of-file: every write end is closed, so the shell exited
    } else if (o > 0) {
      int64 n = read(from_sh, buf, o < IO_CHUNK ? (uint64)o : IO_CHUNK);
      for (int64 i = 0; i < n; i++) emit_char(buf[i]);
      idle = false;
    }

    if (idle) yield();
  }

  wait(sh_pid);
  return 0;
}
