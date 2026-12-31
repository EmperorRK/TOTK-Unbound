// Fireworks for everyone in a session. Each game says its own placed fireworks every two seconds, the whole list at once with
// its show clock: "k <player> <clock> [<x> <y> <z> <reach> <amount> <serial>]..". The shells follow from the serial and the clock
// (fireworks.c), so everybody sees the same ones burst at the same time. A list without spots takes the show away, and one that
// is not said again for a while (its player left) ends by itself. Nothing of it is written to a file.
// TOTK_COOP_FIREWORKS=0: ours stay ours and the others' are not shown.
#include "coop_fireworks.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "cfg.h"
#include "coop_actors.h"
#include "fireworks.h"
#include "platform/platform.h"
#include "vk_particles.h"

#define EVERY_S 2.0
#define FORGET_S 9.0
#define LEAST_S 0.5   // between two lists of one player
#define DRIFT_S 0.25   // the clock of a show is only set again when it is this far off: small steps would show
enum { PLAYERS = 9 };

static struct {
    PlatMutex lock;
    struct { Emitter e[MAX_EMITTERS]; int n, fresh, running; double said, at, ahead; } p[PLAYERS];   // ahead: their clock less ours
} S = {.lock = PLAT_MUTEX_INIT};
static double until;   // atomic: the time at which the last of them is forgotten, s

static double now_s(void) { return (double)plat_now_ns() / 1e9; }

void coop_fireworks_tick(double wall) {
    static double next;
    static int empty = 3;   // how often no spots were said: a few times, for whoever missed one
    const int self = coop_self();
    if (self < 0 || self >= PLAYERS || (wall < next && next - wall < 10)) return;
    next = wall + EVERY_S;
    Emitter e[MAX_EMITTERS];
    char line[2000];
    int n = cfg_bool("TOTK_COOP_FIREWORKS") ? vk_emitters_list(e) : 0, spots = 0;
    int at = snprintf(line, sizeof line, "k %d %.2f", self, fireworks_clock());
    for (int i = 0; i < n; i++) {
        if (e[i].kind != PART_FIREWORK) continue;
        char spot[96];
        int len = snprintf(spot, sizeof spot, " %.1f %.1f %.1f %.1f %.0f %u", (double)e[i].pos[0], (double)e[i].pos[1],
                           (double)e[i].pos[2], (double)e[i].reach, (double)e[i].amount, e[i].serial);
        if (len < 0 || len >= (int)sizeof spot || at + len + 2 > (int)sizeof line) break;
        memcpy(line + at, spot, (size_t)len + 1);
        at += len, spots++;
    }
    empty = spots ? 0 : empty + 1;
    if (empty > 3) { empty = 4; return; }
    line[at] = '\n', line[at + 1] = 0;
    coop_say(line);
}

void coop_fireworks_line(const char *line) {
    int player, used = 0, n = 0;
    double clock;
    if (sscanf(line, "k %d %lf%n", &player, &clock, &used) != 2 || player < 0 || player >= PLAYERS || player == coop_self() ||
        !(clock >= 0 && clock < 1e8))
        return;
    Emitter e[MAX_EMITTERS];
    for (const char *s = line + used; n < MAX_EMITTERS; s += used) {
        Emitter w = {.used = 1, .kind = PART_FIREWORK};
        if (sscanf(s, " %f %f %f %f %f %u%n", &w.pos[0], &w.pos[1], &w.pos[2], &w.reach, &w.amount, &w.serial, &used) != 6) break;
        int fine = w.reach >= 1 && w.reach <= 20 && w.amount >= 10 && w.amount <= 300;
        for (int i = 0; i < 3; i++) fine &= fabsf(w.pos[i]) < 20000;   // not for a NaN either
        if (fine) e[n++] = w;
    }
    const double t = now_s();
    plat_mutex_lock(&S.lock);
    if (t - S.p[player].at < LEAST_S) { plat_mutex_unlock(&S.lock); return; }   // no game says it this often; the next one counts
    memcpy(S.p[player].e, e, sizeof e[0] * (size_t)n);
    S.p[player].n = n, S.p[player].said = clock, S.p[player].at = t, S.p[player].fresh = 1;
    if (!n) S.p[player].running = 0;
    double last = 0;
    for (int i = 0; i < PLAYERS; i++)
        if (S.p[i].n) last = fmax(last, S.p[i].at + FORGET_S);
    __atomic_store(&until, &last, __ATOMIC_RELEASE);
    plat_mutex_unlock(&S.lock);
}

int coop_fireworks_any(void) {
    double last;
    __atomic_load(&until, &last, __ATOMIC_ACQUIRE);
    return last > 0 && now_s() < last && cfg_bool("TOTK_COOP_FIREWORKS");
}

int coop_fireworks_list(CoopFirework *out, int cap, double clock) {
    if (!coop_fireworks_any()) return 0;
    const double t = now_s();
    int n = 0;
    plat_mutex_lock(&S.lock);
    for (int i = 0; i < PLAYERS; i++) {
        if (!S.p[i].n || t - S.p[i].at > FORGET_S) { S.p[i].running = 0; continue; }
        if (S.p[i].fresh) {
            const double ahead = S.p[i].said + (t - S.p[i].at) - clock;
            if (!S.p[i].running || fabs(ahead - S.p[i].ahead) > DRIFT_S) S.p[i].ahead = ahead;
            S.p[i].fresh = 0, S.p[i].running = 1;
        }
        for (int k = 0; k < S.p[i].n && n < cap; k++) out[n++] = (CoopFirework){S.p[i].e[k], clock + S.p[i].ahead};
    }
    plat_mutex_unlock(&S.lock);
    return n;
}
