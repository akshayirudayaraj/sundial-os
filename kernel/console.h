#ifndef _CONSOLE_H
#define _CONSOLE_H

void console_handle_input(char c);
char console_getc(void);
int console_hasc(void);
bool ancestor_has_foreground_pid(int pid);

// pid of the process that gets keyboard input, or -1 for nobody
extern int foreground_pid;

void next_foreground_pid(void);
void reset_escape_state(void);

#endif // _CONSOLE_H