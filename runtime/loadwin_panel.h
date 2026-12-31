// Between the loading window's state (loadwin.c), its diagnostic writer (loadwin_diag.c) and its platform window
// (loadwin_win.c on Windows, loadwin_sdl.c on Linux).
#pragma once
#include "start_clock.h"

// ---- the state, asked by the window's thread
typedef struct {
    StartView at;
    double elapsed_s;
    int failed;
    char why[512];              // empty for a crash
} LwView;
void lw_view(LwView *v);
char *lw_log_take(size_t *n);   // the log text since the last call, the caller's to free; NULL without
void lw_closed(int by_player);  // the window is gone, its thread ends

// ---- diagnostic actions triggered by the window's buttons
int lw_open_log(void);                                    // opens the active log; 1 when launched
int lw_save_diagnostic(void);    // writes a timing report and opens its folder

// Snapshot of the startup state for loadwin_diag.c.
typedef struct {
    StartClock clock;
    double elapsed_s;
    int failed;
} LwSnapshot;
void lw_snapshot(LwSnapshot *out);

// ---- the window (loadwin_win.c / loadwin_sdl.c)
int lw_panel_open(int background);      // on a thread of its own; 0 when it cannot. background: behind all, without focus
void lw_panel_raise(void);              // stay visible above the empty game window
void lw_panel_leave(void);              // the first frame is there
void lw_panel_fail(void);               // shows the failure in front
void lw_panel_wait(void);               // until it is gone
int lw_panel_is_me(void);               // the calling thread is the window's
int lw_console_leave(void);             // leaves a console nobody else uses; 1 when it did
int lw_console_make(void);              // makes one when this run has no output at all; 1 when it did
