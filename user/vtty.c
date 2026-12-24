// vtty.c - a terminal for your shell on the serial console.
//
// CS 1690/2670, Quest 5. Like `getty` on Unix, vtty owns a terminal -- here,
// the serial console -- and runs a shell on it: it makes two pipes, starts
// `sh` with one pipe's read end as its standard input and the other pipe's
// write end as its standard output, and then sits between the shell and the
// serial console for as long as the shell runs. If the shell ever exits,
// vtty starts a new one.
//
//                         to_sh                 from_sh
//     serial  ──► vtty ──► pipe ──► sh ──► pipe ──► vtty ──►  serial
//     keyboard                                                console
//
// vtty is deliberately dumb: it never looks at what passes through it. Every
// byte typed on the serial console goes into the shell's input pipe as soon
// as it arrives, and every byte the shell -- or any program the shell
// starts, which inherits the shell's descriptors -- writes comes out on the
// serial console unchanged. So the shell, and every program it runs, sees
// exactly what a program reading the console directly would see: raw
// keystrokes, one at a time, with no echo. Echoing and editing the command
// line is the shell's job, and a program like snake, which wants every key
// the moment it is pressed, works under vtty just as it does on the bare
// console.
//
// Your graphical terminal emulator (gterm) does the same job for a window.
//
// vtty uses only system calls from the Syscall ABI, by their names there,
// and your printf(); so it builds once you have implemented pipe() and
// close(). Start it from init() once your pipes and your shell work.
//
// vtty waits for two things at once: a key from the keyboard, and output
// from the shell. A thread can block on only one of them (there is no
// select() or poll()), so vtty has two threads. The main thread blocks in
// read() on the shell's output pipe; a second thread, started once, blocks in
// read() on the keyboard. When neither has anything, both sleep in the
// kernel and vtty uses no CPU time. (An earlier version checked each side
// with peek() and yielded in a loop. It was always runnable, so the scheduler
// gave it half of the CPU whenever one other program was computing.)

#include "u_common.h"

#define SHELL "sh"

// Our own standard input and output: the serial console, where init() put
// them.
#define CONSOLE_IN 0
#define CONSOLE_OUT 1

#define CHUNK 128

// Write all n bytes of buf to fd. Returns false if fd stops accepting them
// (for a pipe: nobody reads it any more).
static bool write_all(int fd, const char* buf, uint64 n) {
  while (n > 0) {
    int64 written = write(fd, buf, n);
    if (written <= 0) {
      return false;
    }
    buf += written;
    n -= (uint64)written;
  }
  return true;
}

// The write end of the current shell's input pipe, or -1 between shells.
// The main thread sets it; the keyboard thread reads it for every key.
static volatile int shell_input = -1;

// The keyboard thread: pass every key on to the current shell. It lives as
// long as vtty does. A key that the shell cannot take (it has exited, and
// the next one has not started yet) is dropped.
static void keyboard_thread(void* arg) {
  (void)arg;
  char buf[CHUNK];
  for (;;) {
    int64 n = read(CONSOLE_IN, buf, CHUNK);
    if (n <= 0) {
      break;  // the console is gone; nothing more can arrive
    }
    int fd = shell_input;
    if (fd >= 0) {
      write_all(fd, buf, (uint64)n);
    }
  }
  thread_exit();
}

// Copy the shell's output to the console until the pipe reaches end-of-file:
// the shell, and every program it started that shared its output, has
// exited. Blocks while there is nothing to copy.
static void relay_output(int from_sh) {
  char buf[CHUNK];
  for (;;) {
    int64 n = read(from_sh, buf, CHUNK);
    if (n <= 0 || !write_all(CONSOLE_OUT, buf, (uint64)n)) {
      return;
    }
  }
}

int main(void) {
  if (thread_create(keyboard_thread, nullptr) < 0) {
    printf("vtty: cannot start the keyboard thread\r\n");
    return 1;
  }

  for (;;) {
    int to_sh[2], from_sh[2];
    if (pipe(to_sh) < 0) {
      printf(
          "vtty: cannot make a pipe (does your kernel implement pipe()?)\r\n");
      return 1;
    }
    if (pipe(from_sh) < 0) {
      printf("vtty: cannot make a pipe\r\n");
      close(to_sh[0]);
      close(to_sh[1]);
      return 1;
    }

    int pid = spawn(SHELL, to_sh[0], from_sh[1]);

    // Those two ends are the shell's now. If we kept our copies, the shell
    // could never see end-of-file from us, and we could never notice that it
    // has gone: our writes into to_sh would still find a reader -- us.
    close(to_sh[0]);
    close(from_sh[1]);

    if (pid < 0) {
      printf("vtty: cannot start %s\r\n", SHELL);
      close(to_sh[1]);
      close(from_sh[0]);
      return 1;
    }

    shell_input = to_sh[1];
    relay_output(from_sh[0]);

    // The shell is gone, and so is everything that wrote to its output.
    // Collect it, and start a new one, as getty would.
    shell_input = -1;
    close(to_sh[1]);
    close(from_sh[0]);
    int status = wait(pid);
    printf("\r\n[vtty: %s exited with status %d; starting a new one]\r\n",
           SHELL, status);
  }
}