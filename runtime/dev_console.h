// The developer console (dev_console.c; drawn by ui/dev_console_ui.cpp): commands typed over the game. The key left of 1
// opens and closes it, only when dev_console is on or the game was started with -dev.
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

enum { CONSOLE_LINE = 200, CONSOLE_LINES = 200, CONSOLE_HISTORY = 32 };
typedef enum { CONSOLE_SAID, CONSOLE_DONE, CONSOLE_WRONG } ConsoleKind;
typedef struct { ConsoleKind kind; char text[CONSOLE_LINE]; } ConsoleLine;

void dev_console_allow(void);     // -dev on the command line
int dev_console_allowed(void);
void dev_console_toggle(void);    // any thread. Opens only when it is allowed and nothing else takes the keyboard
void dev_console_close(void);     // any thread
int dev_console_typing(void);     // any thread. 1: it opened, its key may still be on its way; 2: and takes keys
void dev_console_ready(void);     // the first picture with it is drawn: 1 becomes 2

// The thread that draws, all of them
int dev_console_run(const char *line);              // 1: it worked
int dev_console_lines(void);
const ConsoleLine *dev_console_line(int i);         // 0 is the oldest that is kept
const char *dev_console_before(int back);           // the command typed back (1..) commands ago, NULL when there is none
int dev_console_complete(const char *start, char *out, int cap);   // 1: out is the one command that starts so

#ifdef __cplusplus
}
#endif
