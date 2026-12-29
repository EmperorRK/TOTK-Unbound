// The loading window's state (loadwin.h): what the start's threads report, for the window's thread to show.
#include "loadwin.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "host.h"
#include "loadwin_panel.h"
#include "platform/platform.h"

#define TEXT_MOST (16u << 20)   // log text the window has not taken yet; a start that traces more loses the rest here

volatile int lw_taking_log;

static PlatMutex lock = PLAT_MUTEX_INIT;   // for everything below
static _Thread_local int holds;            // this thread has it: a crash report from in there must not wait for it
static volatile int alive;                  // the window lives
static int by_hand;                        // a player's run, not a timed test
static StartClock start;
static struct { uint64_t (*done)(void *ctx); void *ctx; } counter[LW_STAGES];
static struct { char *p; size_t n, room; int lost; } text;
static struct { int set; char why[512]; } failure;
static struct { int stage; double at; } stall_logged = {.stage = -1};
static char kept_path[PLAT_PATH_MAX * 3];

static void enter(void) { plat_mutex_lock(&lock), holds = 1; }
static void leave(void) { holds = 0, plat_mutex_unlock(&lock); }
static double now_s(void) { return (double)plat_process_uptime_ns() / 1e9; }

// ---- the stages
void lw_begin(LwStage s) {
    if (!alive) return;
    enter();
    start_clock_begin(&start, s, now_s());
    leave();
}

void lw_end(LwStage s) {
    if (!alive) return;
    enter();
    start_clock_end(&start, s, now_s());
    counter[s].done = NULL;
    leave();
}

void lw_op(LwStage s, const char *detail) {
    if (!alive) return;
    enter();
    start_clock_op(&start, s, detail, now_s());
    leave();
}

void lw_count(LwStage s, uint64_t total, uint64_t (*done)(void *ctx), void *ctx) {
    if (!alive) return;
    enter();
    start_clock_count(&start, s, total, now_s());
    counter[s].done = done, counter[s].ctx = ctx;
    leave();
}

static void ask_counter(int s, double now) {
    if (counter[s].done) start_clock_done(&start, s, counter[s].done(counter[s].ctx), now);
}

void lw_count_end(LwStage s) {
    if (!alive) return;
    enter();
    ask_counter(s, now_s());
    counter[s].done = NULL;
    leave();
}

void lw_prewarm_overlap(int on) {
    enter();
    start.overlap = on;
    leave();
}

void lw_view(LwView *v) {
    int log_stalled = 0, log_resumed = 0, prev_stage = -1;
    double prev_for = 0;
    uint64_t stall_done = 0, stall_total = 0;
    char stall_op[LW_OP_MAX] = "";

    enter();
    double now = now_s();
    for (int s = 0; s < LW_STAGES; s++) ask_counter(s, now);
    *v = (LwView){.at = start_clock_view(&start, now), .elapsed_s = now, .failed = failure.set};
    memcpy(v->why, failure.why, sizeof v->why);
    if (!failure.set) {
        if (v->at.stalled && v->at.stall_stage != stall_logged.stage) {
            stall_logged.stage = v->at.stall_stage;
            stall_logged.at = now - v->at.stall_for_s;
            log_stalled = 1;
            if (v->at.stall_stage >= 0 && v->at.stall_stage < LW_STAGES) {
                stall_done = start.work[v->at.stall_stage].done;
                stall_total = start.work[v->at.stall_stage].total;
            }
            memcpy(stall_op, v->at.stall_op, sizeof stall_op);
        } else if (!v->at.stalled && stall_logged.stage >= 0) {
            prev_stage = stall_logged.stage;
            prev_for = now - stall_logged.at;
            stall_logged.stage = -1;
            log_resumed = 1;
        }
    }
    leave();

    // Log outside the mutex so lw_log captures the line for the Details view too.
    if (log_stalled) {
        char prog[64] = "";
        if (stall_total)
            snprintf(prog, sizeof prog, ", progress %llu/%llu", (unsigned long long)stall_done, (unsigned long long)stall_total);
        rt_log("loadwin: startup stall detected in stage '%s' (no progress for %.1f s, elapsed %.1f s%s%s%s)",
               start_clock_stage_key(v->at.stall_stage), v->at.stall_for_s, now, prog,
               stall_op[0] ? ", op: " : "", stall_op);
    } else if (log_resumed) {
        rt_log("loadwin: stage '%s' resumed after %.1f s without progress", start_clock_stage_key(prev_stage), prev_for);
    }
}

void lw_snapshot(LwSnapshot *out) {
    enter();
    double now = now_s();
    *out = (LwSnapshot){.clock = start, .elapsed_s = now, .failed = failure.set};
    leave();
}

// ---- the log text
static void text_add(const char *p, size_t n) {
    if (text.n + n > text.room) {
        size_t room = text.room ? text.room : 1u << 16;
        while (room < text.n + n) room *= 2;
        char *bigger = room <= TEXT_MOST ? realloc(text.p, room) : NULL;
        if (!bigger) {
            text.lost = 1;
            return;
        }
        text.p = bigger, text.room = room;
    }
    memcpy(text.p + text.n, p, n);
    text.n += n;
}

static char *text_take(size_t *n) {
    char *p = text.p;
    *n = text.n;
    text.p = NULL, text.n = text.room = 0;
    return p;
}

void lw_log(const char *p, size_t n) {
    if (!lw_taking_log || holds) return;
    enter();
    if (lw_taking_log) text_add(p, n);
    leave();
}

char *lw_log_take(size_t *n) {
    enter();
    int lost = text.lost;
    text.lost = 0;
    char *p = text_take(n);
    leave();
    if (!lost || !p) return p;
    static const char note[] = "\n[loading window: log lines dropped here; logs\\totk.log has them all]\n";
    char *longer = realloc(p, *n + sizeof note);
    if (!longer) return p;
    memcpy(longer + *n, note, sizeof note - 1);
    *n += sizeof note - 1;
    return longer;
}

static void text_drop(void) {
    size_t n;
    lw_taking_log = 0;
    enter();
    free(text_take(&n));
    leave();
}

// ---- from the start to the end
static void read_kept(void) {
    const char *profile = rt_config()->profile;
    kept_path[0] = 0;
    if (profile && snprintf(kept_path, sizeof kept_path, "%s/loading-time.txt", profile) >= (int)sizeof kept_path)
        kept_path[0] = 0;
    uint64_t size = 0;
    uint8_t *file = kept_path[0] ? plat_file_read(kept_path, &size) : NULL;
    char kept[256];
    snprintf(kept, sizeof kept, "%.*s", (int)(size < sizeof kept ? size : sizeof kept - 1), file ? (const char *)file : "");
    free(file);
    start_clock_init(&start, kept);
}

// totk.manifest lets Windows start a run without a console. Without a panel either, it gets one, and the lines so far.
static void console_instead(const char *early, size_t early_n) {
    if (!lw_console_make()) return;
    fwrite(early, 1, early_n, stderr);
    fflush(stderr);
}

static int wanted(void) {
    const char *gpu = rt_config()->gpu;
    return !cfg_bool("TOTK_CONSOLE") && !(gpu && !strcmp(gpu, "null"));
}

void lw_start(const char *early, size_t early_n) {
    if (!wanted()) {
        console_instead(early, early_n);
        return;
    }
    by_hand = rt_config()->seconds <= 0;
    const char *background = cfg_get("TOTK_BACKGROUND_WINDOW");
    enter();
    stall_logged.stage = -1, stall_logged.at = 0;
    failure.set = 0, failure.why[0] = 0;
    read_kept();
    start_clock_begin(&start, LW_START, now_s());
    start_clock_op(&start, LW_START, "Opening the player profile", now_s());
#ifdef _WIN32
    // Only the Windows Details pane consumes the live log.
    text_add(early, early_n);
    lw_taking_log = 1;
#endif
    leave();
    alive = 1;   // before the window's thread runs: a player who closes it at once clears it
    if (!lw_panel_open(background && atoi(background))) {
        alive = 0;
        text_drop();
        console_instead(early, early_n);
        rt_log("loadwin: the loading window did not open; the console stays");
        return;
    }
    if (lw_console_leave())
        rt_log("loadwin: the console window is closed; the log is in the loading window's Details and in the log file "
               "(console = 1 keeps the console)");
}

void lw_game_window(void) {
    if (!alive) return;
    lw_op(LW_GAME, "Creating the Vulkan swapchain");
    lw_panel_raise();
}

void lw_first_frame(void) {
    if (!alive) return;
    double now = now_s();
    enter();
    start_clock_window(&start, now);
    memset(counter, 0, sizeof counter);
    double kept = start.kept_window;
    leave();
    if (kept > 0)
        rt_log("loadwin: the first frame appeared %.0f ms after the process start (the recent starts: %.0f ms)", now * 1000,
               kept * 1000);
    else rt_log("loadwin: the first frame appeared %.0f ms after the process start", now * 1000);
    lw_panel_leave();
}

void lw_closed(int by_player) {
    alive = 0;
    text_drop();
    char keep[512];
    enter();
    int failed = failure.set;
    size_t n = start_clock_keep(&start, keep, sizeof keep);
    leave();
    if (failed) return;   // who called lw_fatal ends the process
    if (by_player) {
        rt_log("loadwin: the player closed the loading window; the game exits");
        plat_exit(0);
    }
    if (n && kept_path[0] && !plat_file_write_atomic(kept_path, keep, n)) rt_log("loadwin: cannot write %s", kept_path);
}

void lw_fatal(const char *why) {
    // The window's own thread cannot show its failure, and one that failed inside the lock would wait for itself
    if (!alive || !by_hand || holds || lw_panel_is_me()) return;
    enter();
    failure.set = 1;
    snprintf(failure.why, sizeof failure.why, "%s", why ? why : "");
    leave();
    lw_panel_fail();
    lw_panel_wait();
}
