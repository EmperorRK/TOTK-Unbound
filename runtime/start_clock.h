// How far a start is, how long it still takes, and whether a stage has stalled: the stages of a start, their counted work,
// their live current operation, and the timeline of the recent starts they are measured against. Only sums over times the
// caller gives, no clock, lock or file of its own, so tests/loadwin_pace.c runs whole starts through it in a moment. The
// loading window (loadwin.c) is its user.
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "loadwin.h"

#define LW_STALL_DEFAULT_S 30.0
#define LW_OP_MAX 128

typedef struct { double from, to; } Span;   // seconds since the process start

// Counted work: how much was done at each quarter second of the last twelve
enum { TEMPO_PER_S = 4, TEMPO_TICKS = 12 * TEMPO_PER_S + 1 };
typedef struct {
    uint64_t total, done;
    uint64_t at[TEMPO_TICKS];
    double since;            // when tick 0 was
    int64_t tick;            // the last one noted, -1 none
    double left, asked;      // the time left as shown, negative unknown; when it was last worked out
} Work;

typedef struct {
    enum { STAGE_AHEAD, STAGE_RUNS, STAGE_OVER } state[LW_STAGES];
    Span span[LW_STAGES];
    Work work[LW_STAGES];
    double last_progress[LW_STAGES];   // when the stage last began, advanced its count, or changed its operation
    char op[LW_STAGES][LW_OP_MAX];     // current operation text for each stage
    int overlap;             // the game's start does not wait for the shaders and pipelines
    double window;           // when the game window opened, 0 before
    double kept_window;      // the recent starts': 0 unknown
    Span kept[LW_STAGES];    // all 0: unknown, or the stage did not run
    double share, viewed;    // the last share given and when
} StartClock;

typedef struct {
    int stage;               // the stage to name
    uint64_t done, total;    // its counted work, total 0 without
    double task_left_s;      // its time left, negative when unknown
    int other;               // another counted stage running beside it, -1 without
    uint64_t other_done, other_total;
    double share;            // 0..1 of the whole start, never less than before and below 1 until the game window opens
    double game_left_s;      // until the game window, negative when unknown
    char op[LW_OP_MAX];      // live current operation for stage, empty when none
    int stalled;             // 1 when an active stage has not advanced for >= LW_STALL_DEFAULT_S
    int stall_stage;         // which LwStage stalled, -1 when none
    double stall_for_s;      // seconds without progress in stall_stage
    char stall_op[LW_OP_MAX];   // current operation in stall_stage
} StartView;

void start_clock_init(StartClock *c, const char *kept);   // kept: loading-time.txt, NULL without one
void start_clock_begin(StartClock *c, LwStage s, double now);
void start_clock_end(StartClock *c, LwStage s, double now);
void start_clock_op(StartClock *c, LwStage s, const char *detail, double now);
void start_clock_count(StartClock *c, LwStage s, uint64_t total, double now);
void start_clock_done(StartClock *c, LwStage s, uint64_t done, double now);
StartView start_clock_view(StartClock *c, double now);
void start_clock_window(StartClock *c, double now);       // the game window is there: every stage is over
// Stable ASCII identifier for logs and diagnostic reports ("start", "gpu", "files", "mods", "mod_merge", "shaders", "pipelines", "game").
const char *start_clock_stage_key(int s);
// The text to keep for the next start, halfway between this start and the kept ones, so one start's own quirks move the
// next estimate only so far. Returns its length, 0 when the game window never opened.
size_t start_clock_keep(const StartClock *c, char *out, size_t room);
