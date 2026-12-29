// The loading window: what a player sees from the start until the first present. A panel in the middle of the screen
// names the stage the start is in, its current operation, how far its counted work is, and about when the game starts; its
// Details button shows this run's log, and Open log / Save report help diagnose slow or stalled starts. When the start
// fails, it stays open and shows why. Runs on Windows (loadwin_win.c) and Linux/SDL3 (loadwin_sdl.c).
//
// On Windows, a run Windows gave a console of its own (from Explorer, a shortcut, a frontend) leaves it, so the panel is
// all there is; one started in a terminal keeps that. console = 1 (TOTK_CONSOLE) keeps the console and shows no panel.
//
// loadwin.c holds the state, start_clock.c works out the times and stall detection, loadwin_diag.c writes timing
// reports, hearts.c draws the hearts, loadwin_win.c and loadwin_sdl.c are the platform windows.
#pragma once
#include <stddef.h>
#include <stdint.h>

// The stages in loading-time.txt: the main thread goes through LW_START,
// LW_FILES, LW_MODS, LW_MOD_MERGE (when applicable) and LW_GAME while the prewarm thread (boot.c prepare_pipelines) does
// LW_GPU, LW_SHADERS and LW_PIPELINES.
typedef enum {
    LW_START,       // settings, the game's code
    LW_GPU,         // the Vulkan device
    LW_FILES,       // Loading game files (romfs.c)
    LW_MODS,        // Checking installed mods (mods.c)
    LW_MOD_MERGE,   // Merging mods (rom_sizes.c)
    LW_SHADERS,     // Preparing shaders (gfx_ahead.c)
    LW_PIPELINES,   // Building pipelines (vk_warm.c)
    LW_GAME,        // Starting game (boot.c, until the first present)
    LW_STAGES
} LwStage;

// Opens the panel for a game run, after the log's beginning (early) was written. Not with console = 1 or without a GPU.
void lw_start(const char *early, size_t early_n);

// A stage begins and ends; any thread. One that never begins is never named.
void lw_begin(LwStage s);
void lw_end(LwStage s);
// Live operation text is a fixed description without paths or user input. NULL or empty clears it. Any thread.
// Changing the text resets the stage's stall timer; repeating the same text does not.
void lw_op(LwStage s, const char *detail);
// A running stage can count its work: done(ctx) says how much of total is finished. The panel's thread asks it a few
// times a second until lw_count_end has returned, so ctx lives that long.
void lw_count(LwStage s, uint64_t total, uint64_t (*done)(void *ctx), void *ctx);
void lw_count_end(LwStage s);
void lw_prewarm_overlap(int on);   // 1: the game starts without waiting for LW_SHADERS and LW_PIPELINES

// Log text for the Details view. rt_log_raw looks at lw_taking_log first, so a log line costs nothing later on.
extern volatile int lw_taking_log;
void lw_log(const char *p, size_t n);

void lw_game_window(void);         // the game window is on the screen
void lw_first_frame(void);         // its first successful present dismisses the panel
// The game stops before that: the panel shows it, with the message (NULL for a crash) and the log, and the call returns
// when the player has closed it. At once without a panel, and in a test run (--seconds).
void lw_fatal(const char *why);
