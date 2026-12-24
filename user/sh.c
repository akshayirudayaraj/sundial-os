// sh.c - the shell: command logic and line editing, but no drawing.
//
// It reads raw keystrokes from descriptor 0, echoes them (and handles
// backspace) on descriptor 1, and writes all its other output to descriptor 1
// as well, through the sterm_* functions. It does not know whether it runs
// behind gterm (in a window) or behind vtty (on the serial console): both
// pass on every keystroke as is and draw whatever the shell writes.
//
// Programs it starts inherit its descriptors 0 and 1, so their output ends up
// in the same terminal, and their input comes from it.

#include "u_common.h"
#include "u_sterm.h"
#include "u_string.h"

#define PROMPT "$ "
#define LINE_MAX 128

static struct sterm out;

// Skip leading spaces.
static const char* skip_spaces(const char* s) {
  while (*s == ' ') s++;
  return s;
}

// If `line` starts with the word `cmd` (followed by a space or the end of
// the line), return a pointer to the rest of the line after it; else NULL.
static const char* match(const char* line, const char* cmd) {
  size_t n = strlen(cmd);
  if (strncmp(line, cmd, n) != 0) return 0;
  if (line[n] != '\0' && line[n] != ' ') return 0;
  return skip_spaces(line + n);
}

static void cmd_help(void) {
  sterm_puts(&out,
             "commands:\n"
             "  help            show this list\n"
             "  clear           clear the screen\n"
             "  echo <text>     print <text>\n"
             "  ps              list processes\n"
             "  uptime          time since boot\n"
             "  <prog> [&]      run a program (& = in the background)\n"
             "  run <prog> [&]  same, for a program named like a command\n"
             "  wait <pid>      wait for a background program\n"
             "  a | b [| ...]   pipeline: a's output is b's input\n"
             "  exit            end this shell\n");
}

// Room for every process the kernel can have (N_PROC is 16).
#define PS_MAX 16

static void cmd_ps(void) {
  struct proc_info procs[PS_MAX];
  int n = process_info(procs, PS_MAX);

  sterm_printf(&out, "%-4s %-5s %-12s %s\n", "PID", "PPID", "NAME", "STATE");
  for (int i = 0; i < n; i++) {
    sterm_printf(&out, "%-4d %-5d %-12s %s\n", procs[i].pid, procs[i].parent_pid,
                 procs[i].name, procs[i].state);
  }
}

static void cmd_uptime(void) {
  uint64 ms = ticks();
  sterm_printf(&out, "up %lu.%03lu s\n", ms / 1000, ms % 1000);
}

// Parse a non-negative decimal number. Return -1 if `s` is not one.
static int parse_int(const char* s) {
  if (*s < '0' || *s > '9') return -1;
  int n = 0;
  while (*s >= '0' && *s <= '9') {
    n = n * 10 + (*s - '0');
    s++;
  }
  s = skip_spaces(s);
  return *s == '\0' ? n : -1;
}

// Run the program named at the start of `cmd`, with the shell's own
// descriptors 0 and 1. A trailing "&" runs it in the background: print its
// PID and return at once. Otherwise wait for it and print its exit status.
static void cmd_spawn(const char* cmd) {
  char name[PROC_INFO_NAME_LEN];
  size_t n = 0;
  while (cmd[n] != '\0' && cmd[n] != ' ' && cmd[n] != '&') {
    if (n == sizeof(name) - 1) {
      sterm_puts(&out, "program name too long\n");
      return;
    }
    name[n] = cmd[n];
    n++;
  }
  name[n] = '\0';

  const char* rest = skip_spaces(cmd + n);
  bool background = false;
  if (*rest == '&') {
    background = true;
    rest = skip_spaces(rest + 1);
  }
  if (n == 0 || *rest != '\0') {
    sterm_puts(&out, "usage: <program> [&]\n");
    return;
  }

  int pid = spawn(name, STDIN, STDOUT);
  if (pid < 0) {
    sterm_printf(&out, "%s: no such program\n", name);
    return;
  }

  if (background) {
    sterm_printf(&out, "[%d] %s\n", pid, name);
  } else {
    int status = wait(pid);
    sterm_printf(&out, "%s (pid %d) exited with status %d\n", name, pid, status);
  }
}

static void cmd_wait(const char* args) {
  int pid = parse_int(args);
  if (pid < 0) {
    sterm_puts(&out, "usage: wait <pid>\n");
    return;
  }

  // wait() also returns -1 for a PID that is not our child, so check first.
  struct proc_info procs[PS_MAX];
  int n = process_info(procs, PS_MAX);
  bool is_child = false;
  for (int i = 0; i < n; i++) {
    if (procs[i].pid == pid && procs[i].parent_pid == getpid()) is_child = true;
  }
  if (!is_child) {
    sterm_printf(&out, "wait: %d is not a child of this shell\n", pid);
    return;
  }

  int status = wait(pid);
  sterm_printf(&out, "[%d] exited with status %d\n", pid, status);
}

// Does `s` contain the character `c`?
static bool contains(const char* s, char c) {
  for (; *s != '\0'; s++) {
    if (*s == c) return true;
  }
  return false;
}

// ---------------------------------------------------------------------------
// Pipelines: "a | b | c", where each stage is a program name, optionally
// with "run" in front ("run lines | upper").

#define PIPELINE_MAX 8

// Copy the program name of one stage, `stage[0..len)`, into `name`. Returns
// false (after printing why) if the stage is not exactly one word, with an
// optional "run" in front.
static bool parse_stage(const char* stage, size_t len, char name[PROC_INFO_NAME_LEN]) {
  // trim spaces at both ends
  while (len > 0 && *stage == ' ') {
    stage++;
    len--;
  }
  while (len > 0 && stage[len - 1] == ' ') len--;

  // an optional "run " in front
  if (len > 4 && strncmp(stage, "run ", 4) == 0) {
    stage += 4;
    len -= 4;
    while (len > 0 && *stage == ' ') {
      stage++;
      len--;
    }
  }

  if (len == 0) {
    sterm_puts(&out, "pipeline: missing program name\n");
    return false;
  }
  for (size_t i = 0; i < len; i++) {
    if (stage[i] == ' ' || stage[i] == '&') {
      sterm_puts(&out, "pipeline: each stage must be one program name\n");
      return false;
    }
  }
  if (len >= PROC_INFO_NAME_LEN) {
    sterm_puts(&out, "pipeline: program name too long\n");
    return false;
  }

  memcpy(name, stage, len);
  name[len] = '\0';
  return true;
}

// Split `line` at every '|' into program names. Returns the number of stages,
// or -1 (after printing why) if the line is not a valid pipeline.
static int parse_pipeline(const char* line, char names[PIPELINE_MAX][PROC_INFO_NAME_LEN]) {
  int n = 0;
  const char* start = line;
  for (const char* c = line;; c++) {
    if (*c == '|' || *c == '\0') {
      if (n == PIPELINE_MAX) {
        sterm_printf(&out, "pipeline: at most %d programs\n", PIPELINE_MAX);
        return -1;
      }
      if (!parse_stage(start, (size_t)(c - start), names[n])) return -1;
      n++;
      if (*c == '\0') break;
      start = c + 1;
    }
  }
  return n;
}

// Run the programs names[0..n) as a pipeline: names[0] reads the shell's
// descriptor 0, names[n - 1] writes the shell's descriptor 1, and the output
// of each other stage feeds the input of the next through a pipe. Wait for
// every one of them before returning.
static void run_pipeline(char names[PIPELINE_MAX][PROC_INFO_NAME_LEN], int n) {
  int pids_to_wait_on[n];
  int pids_waiting_on_count = 0;

  int read_fd;
  int write_fd;
  int fds[2];
  for (int i = 0; i < n; i++) {
    read_fd = (i == 0) ? 0 : read_fd;

    if (i == n - 1) {
      write_fd = 1;
    } else {
      if (pipe(fds) < 0) {
        if (read_fd != 0) close(read_fd);
        break;
      }

      write_fd = fds[1];
    }

    int pid = spawn(names[i], read_fd, write_fd);

    if (read_fd != 0) close(read_fd);
    if (write_fd != 1) {
      read_fd = fds[0];
      close(write_fd);
    }

    if (pid == -1) {
      if (write_fd != 1) close(fds[0]);
      break; // must come after close for partials
    }

    pids_to_wait_on[pids_waiting_on_count++] = pid;
  }

  for (int i = 0; i < pids_waiting_on_count; i++) {
    wait(pids_to_wait_on[i]);
  }
}

// static void create_sequential_pipe(char prog_name[PROC_INFO_NAME_LEN], int read_pipe_fds[2], int write_pipe_fds[2]) {
//   spawn(prog_name, read_pipe_fds[0], write_pipe_fds[1]);
// }

static void cmd_pipeline(const char* line) {
  char names[PIPELINE_MAX][PROC_INFO_NAME_LEN];
  int n = parse_pipeline(line, names);
  if (n < 0) return;
  run_pipeline(names, n);
}

// Run one command line. Returns false if the shell should exit.
static bool run(const char* line) {
  line = skip_spaces(line);
  const char* args;

  if (*line == '\0') {
    // empty line: nothing to do
  } else if (contains(line, '|')) {
    cmd_pipeline(line);
  } else if (match(line, "exit")) {
    return false;
  } else if (match(line, "help")) {
    cmd_help();
  } else if (match(line, "clear")) {
    sterm_clear(&out);
  } else if ((args = match(line, "echo"))) {
    sterm_printf(&out, "%s\n", args);
  } else if (match(line, "ps")) {
    cmd_ps();
  } else if (match(line, "uptime")) {
    cmd_uptime();
  } else if ((args = match(line, "wait"))) {
    cmd_wait(args);
  } else if ((args = match(line, "run"))) {
    cmd_spawn(args);
  } else {
    cmd_spawn(line);
  }
  return true;
}

// Read one keystroke from descriptor 0. Returns false at end-of-file (the
// terminal emulator closed our input pipe) or on an error.
static bool read_key(char* c) {
  return read(STDIN, c, 1) == 1;
}

int main(void) {
  sterm_init(&out);
  sterm_puts(&out, "Sundial OS shell. Type 'help'.\n");

  // The line typed so far. Enter runs it; backspace (0x08 or 0x7F) removes
  // the last character but never goes past the prompt.
  char line[LINE_MAX];
  int len = 0;
  sterm_puts(&out, PROMPT);

  char ch;
  while (read_key(&ch)) {
    if (ch == '\e') {
      // An escape sequence (an arrow key, say: ESC [ A). We have no use for
      // it, so skip it: ESC [ is followed by parameters and ends with a
      // letter.
      if (!read_key(&ch)) break;
      if (ch == '[') {
        do {
          if (!read_key(&ch)) return 0;
        } while (!((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || ch == '~'));
      }
    } else if (ch == '\r' || ch == '\n') {
      sterm_putc(&out, '\n');
      line[len] = '\0';
      if (!run(line)) break;
      len = 0;
      sterm_puts(&out, PROMPT);
    } else if (ch == 0x08 || ch == 0x7F) {
      if (len > 0) {
        len--;
        sterm_puts(&out, "\b \b");
      }
    } else if (ch >= ' ' && ch <= '~') {
      // printable; anything else (control keys) is ignored
      if (len < LINE_MAX - 1) {
        line[len++] = ch;
        sterm_putc(&out, ch);
      }
    }
  }

  return 0;
}
