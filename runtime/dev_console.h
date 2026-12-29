// Quake-style in-game developer console (dev_console.c), toggled with ` (backtick).
// Off by default: enabled only when -dev is passed on the command line or dev_console = 1
// (TOTK_DEV_CONSOLE=1) in totk.ini.
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    DEV_CON_INFO = 0,
    DEV_CON_OK   = 1,
    DEV_CON_WARN = 2,
    DEV_CON_ERR  = 3,
};

enum {
    DEV_CON_MAX_LINES   = 256,
    DEV_CON_LINE_CAP    = 256,
    DEV_CON_MAX_HISTORY = 64,
};

typedef struct {
    int level;
    char text[DEV_CON_LINE_CAP];
} DevConsoleLine;

// Called by cmdline.c when -dev is passed.
void dev_console_enable_cli(void);
int  dev_console_cli_enabled(void);

// 1 when -dev was passed OR TOTK_DEV_CONSOLE is enabled.
int  dev_console_enabled(void);

// Open/close state (toggled by ` when enabled).
int  dev_console_is_open(void);
void dev_console_set_open(int open);
void dev_console_toggle(void);

// Execute one command line (e.g. "tp 0 200 0", "time noon", "help"). Returns 1 on success, 0 on error.
int  dev_console_exec(const char *line);

// Clear output buffer.
void dev_console_clear(void);

// Read output lines (oldest = 0, newest = count - 1).
int  dev_console_line_count(void);
int  dev_console_line_get(int index, DevConsoleLine *out);

// Command history (0 = oldest, count - 1 = most recent).
int  dev_console_history_count(void);
const char *dev_console_history_get(int index);

// Tab-complete a command prefix into out. Returns 1 if a match was written, 0 otherwise.
int  dev_console_complete(const char *prefix, char *out, size_t cap);

#ifdef __cplusplus
}
#endif
