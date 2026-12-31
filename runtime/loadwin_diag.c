// Use only the loading clock and build identifiers. The driver and mod list may be busy, and the raw log can
// contain personal paths. The player can open the log separately.
#include <stdio.h>
#include <time.h>

#include "host.h"
#include "loadwin_panel.h"
#include "platform/platform.h"

int lw_open_log(void) {
    const char *path = rt_log_path();
    return path && plat_open_log(path);
}

int lw_save_diagnostic(void) {
    LwSnapshot snap;
    lw_snapshot(&snap);
    StartClock *c = &snap.clock;
    StartView v = start_clock_view(c, snap.elapsed_s);
    char report[8192];
    int n = snprintf(report, sizeof report,
                     "TOTK: Unbound startup report\nbuild: %s\ngame: %d.%d.%d\nelapsed_s: %.2f\n"
                     "active_stage: %s\nstatus: %s\nstalled_stage: %s\nstalled_for_s: %.2f\n"
                     "stage\tstate\tbegin_s\tend_s\tlast_progress_s\tcompleted/total\toperation\n",
                     rt_port_version, rt_game_version / 100, rt_game_version / 10 % 10, rt_game_version % 10,
                     snap.elapsed_s, start_clock_stage_key(v.stage), snap.failed ? "failed" : v.stalled ? "stalled" : "running",
                     v.stalled ? start_clock_stage_key(v.stall_stage) : "-", v.stall_for_s);
    for (int s = 0; s < LW_STAGES; s++) {
        if (c->state[s] == STAGE_AHEAD) continue;
        if (n < 0 || (size_t)n >= sizeof report) return 0;
        int running = c->state[s] == STAGE_RUNS;
        int wrote = snprintf(report + n, sizeof report - (size_t)n, "%s\t%s\t%.2f\t%.2f\t%.2f\t%llu/%llu\t%s\n",
                             start_clock_stage_key(s), running ? "running" : "done", c->span[s].from,
                             running ? snap.elapsed_s : c->span[s].to, c->last_progress[s],
                             (unsigned long long)c->work[s].done, (unsigned long long)c->work[s].total, c->op[s]);
        if (wrote < 0) return 0;
        n += wrote;
    }
    const char *profile = rt_config()->profile;
    char folder[PLAT_PATH_MAX * 3], path[sizeof folder + 80], stamp[32];
    if (!profile || !*profile || (size_t)n >= sizeof report ||
        snprintf(folder, sizeof folder, "%s/reports", profile) >= (int)sizeof folder) return 0;
    struct tm now;
    plat_local_time(&now);
    if (!strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &now)) return 0;
    plat_file_mkdir_p(folder);
    for (int i = 1; i <= 100; i++) {
        snprintf(path, sizeof path, "%s/totk-stall-%s-%d.txt", folder, stamp, i);
        if (plat_file_exists(path)) continue;
        if (!plat_file_write_atomic(path, report, (size_t)n)) break;
        rt_log("loadwin: saved startup report %s", path);
        plat_open_folder(folder);
        return 1;
    }
    rt_log("loadwin: could not save startup report in %s", folder);
    return 0;
}
