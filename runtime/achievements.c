// The achievements' engine (achievements.h): what counts, when it unlocks, the file and the thread.
//
// An achievement unlocks when a look finds its goal reached. If the look before did not, it was reached just now, and that
// is news: a pop-up and a chime. If the save was loaded with it, it is unlocked without either, and one line says how many
// there were. A goal reached while a cheat is on is remembered as held: no later look and no load unlocks it, only reaching
// it again without cheats from an earlier save does.
#include "achievements.h"

#include <errno.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "achievements_hashes.h"
#include "armor_sets.h"
#include "cfg.h"
#include "cheats.h"
#include "frame_rate.h"
#include "fs.h"
#include "game_flags.h"
#include "host.h"
#include "platform/platform.h"
#include "spawner.h"

enum { NOTES = 32, LOOK_MS = 1000 };
#define SECOND 1000000000ull
#define LOAD_NS (10 * SECOND)       // a load puts the save's values in place well within this
#define CHEAT_NS (3 * SECOND)       // a look comes once a second, so a cheat counts a little longer than it is on

static PlatMutex lock = PLAT_MUTEX_INIT;
static struct {
    AchState state[ACH_MOST];
    bool reached[ACH_MOST];         // at the last look
    bool looked;                    // there was one since the last load
    AchNote notes[NOTES];
    int first, waiting;
} S;                                // under lock
static _Atomic int paused, cheated, reset_asked;

// ---- progress

static bool on(AchRead read, uint32_t hash) {
    uint32_t v = 0;
    return read('B', hash, &v) && v;
}

static int numbered(const AchDef *d, AchRead read) {
    int n = 0;
    for (int i = 0; i < d->count; i++) {
        char name[64];
        uint32_t v = 0;
        snprintf(name, sizeof name, d->names[0], i);
        n += read('E', game_flag_hash(name), &v) && v == d->value;
    }
    return n;
}

static int changed(const uint32_t *hashes, int count, uint32_t from, AchRead read) {
    int n = 0;
    for (int i = 0; i < count; i++) {
        uint32_t v = 0;
        n += read('E', hashes[i], &v) && v && v != from;
    }
    return n;
}

static int set(const uint32_t *hashes, int count, AchRead read) {
    int n = 0;
    for (int i = 0; i < count; i++) n += on(read, hashes[i]);
    return n;
}

#define COUNT(a) ((int)(sizeof(a) / sizeof *(a)))

int ach_progress(const AchDef *d, AchRead read) {
    const int unit = d->unit ? d->unit : 1;
    int64_t sum = 0;
    switch (d->kind) {
    case ACH_FLAGS:
        for (int i = 0; d->names[i]; i++) sum += on(read, game_flag_hash(d->names[i]));
        break;
    case ACH_SUM:
        for (int i = 0; d->names[i]; i++) {
            uint32_t v = 0;
            if (read('I', game_flag_hash(d->names[i]), &v) && (int32_t)v > 0) sum += (int32_t)v;
        }
        sum /= unit;
        break;
    case ACH_REAL: {
        float f = 0;
        uint32_t v = 0;
        if (read('F', game_flag_hash(d->names[0]), &v)) memcpy(&f, &v, sizeof f);
        if (f > 0 && f < 1e9f) sum = (int64_t)(f + 0.5f) / unit;
        break;
    }
    case ACH_NUMBERED: sum = numbered(d, read); break;
    case ACH_SET: sum = set(d->hashes, d->count, read); break;
    case ACH_CHANGED: sum = changed(d->hashes, d->count, d->value, read); break;
    case ACH_KOROKS:   // one seed for a Korok found, two for one brought to its friend
        sum = set(kKorokAlone, COUNT(kKorokAlone), read) +
              2 * changed(kKorokCarried, COUNT(kKorokCarried), game_flag_hash("NotClear"), read);
        break;
    case ACH_ALL: break;
    }
    return sum < d->target ? (int)sum : d->target;
}

int ach_target(int i) {
    if (ach_defs[i].kind != ACH_ALL) return ach_defs[i].target;
    int n = 0;
    for (int k = 0; k < ach_count; k++) n += ach_defs[k].kind != ACH_ALL && !ach_defs[k].extra;
    return n;
}

// ---- notes

static bool push(AchNoteKind kind, int n, unsigned items, uint8_t *icon) {
    plat_mutex_lock(&lock);
    const bool room = S.waiting < NOTES;
    if (room) S.notes[(S.first + S.waiting++) % NOTES] = (AchNote){kind, n, items, icon};
    plat_mutex_unlock(&lock);
    if (!room) free(icon);
    return room;
}

bool ach_note_push(AchNoteKind kind, int n) { return ach_note_push_items(kind, n, 0); }

bool ach_note_push_items(AchNoteKind kind, int n, unsigned items) {
    const char *of = items ? ach_reward(n)[__builtin_ctz(items)] : kind == ACH_NOTE_UNLOCKED ? ach_defs[n].icon : NULL;
    uint8_t *icon = of ? calloc(ACH_ICON * ACH_ICON, 4) : NULL;
    if (icon && !armor_icon(of, icon, ACH_ICON * 4, ACH_ICON)) free(icon), icon = NULL;
    return push(kind, n, items, icon);
}

bool ach_note_take(AchNote *out) {
    plat_mutex_lock(&lock);
    const bool some = S.waiting > 0;
    if (some) *out = S.notes[S.first], S.first = (S.first + 1) % NOTES, S.waiting--;
    plat_mutex_unlock(&lock);
    return some;
}

// ---- a look

void ach_look_afresh(void) {
    plat_mutex_lock(&lock);
    S.looked = false;
    plat_mutex_unlock(&lock);
}

bool ach_look(AchRead read, bool cheating, int64_t now) {
    // Until Link has Ultrahand he is in the prologue, where he has all hearts and stamina and little of it is his yet.
    if (!on(read, game_flag_hash("IsGet.Obj_OneTouchBond"))) {
        ach_look_afresh();
        return false;
    }
    int progress[ACH_MOST], news[ACH_MOST], n = 0, found = 0, others = 0;
    bool save = false;
    for (int i = 0; i < ach_count; i++) progress[i] = ach_progress(&ach_defs[i], read);

    plat_mutex_lock(&lock);
    for (int pass = 0; pass < 2; pass++)   // the one for all the others comes last
        for (int i = 0; i < ach_count; i++) {
            const bool all = ach_defs[i].kind == ACH_ALL;
            if (all != (pass == 1)) continue;
            AchState *s = &S.state[i];
            s->progress = all ? others : progress[i];
            const bool reached = s->progress >= ach_target(i), just_now = reached && S.looked && !S.reached[i];
            S.reached[i] = reached;
            if (reached && !s->at) {
                if (cheating) {
                    if (just_now && !all && !s->held) s->held = save = true;
                } else if (just_now || !s->held) {
                    *s = (AchState){.at = now, .progress = s->progress, .found = !just_now};
                    save = true;
                    if (just_now) news[n++] = i;
                    else found++;
                }
            }
            others += !all && !ach_defs[i].extra && s->at;
        }
    S.looked = true;
    plat_mutex_unlock(&lock);

    for (int k = 0; k < n; k++) {
        rt_log("achievements: %s unlocked", ach_defs[news[k]].id);
        ach_note_push(ACH_NOTE_UNLOCKED, news[k]);
    }
    if (found) {
        rt_log("achievements: %d found in the loaded save", found);
        ach_note_push(ACH_NOTE_FOUND, found);
    }
    return save;
}

bool ach_reached(int i) {
    bool yes = true;
    plat_mutex_lock(&lock);
    yes = S.looked && S.reached[i] && S.state[i].at;
    if (ach_defs[i].kind == ACH_ALL)   // it counts the profile's; a new playthrough in it has still to reach them
        for (int k = 0; k < ach_count && yes; k++)
            if (ach_defs[k].kind != ACH_ALL && !ach_defs[k].extra) yes = S.reached[k] && S.state[k].at;
    plat_mutex_unlock(&lock);
    return yes;
}

// ---- for others

void ach_state(int i, AchState *out) {
    plat_mutex_lock(&lock);
    *out = S.state[i];
    plat_mutex_unlock(&lock);
}

int ach_unlocked(void) {
    int n = 0;
    plat_mutex_lock(&lock);
    for (int i = 0; i < ach_count; i++) n += S.state[i].at != 0;
    plat_mutex_unlock(&lock);
    return n;
}

bool ach_paused(void) { return atomic_load(&paused); }
bool ach_cheated(void) { return atomic_load(&cheated); }
void ach_reset(void) { atomic_store(&reset_asked, 1); }

// ---- the file: a line each, "<id> <Unix time>" (with " found" behind it) or "<id> held"

bool ach_file_read(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return errno == ENOENT;
    char line[128];
    plat_mutex_lock(&lock);
    while (fgets(line, sizeof line, f)) {
        char id[48], what[24], how[16] = "";
        if (sscanf(line, "%47s %23s %15s", id, what, how) < 2 || id[0] == '#') continue;
        for (int i = 0; i < ach_count; i++) {
            if (strcmp(ach_defs[i].id, id)) continue;
            S.state[i] = (AchState){.held = !strcmp(what, "held"), .at = strtoll(what, NULL, 10), .found = !strcmp(how, "found")};
        }
    }
    plat_mutex_unlock(&lock);
    const bool ok = !ferror(f);
    fclose(f);
    return ok;
}

bool ach_file_write(const char *path) {
    char next[1100];
    if (snprintf(next, sizeof next, "%s.new", path) >= (int)sizeof next) return false;
    FILE *f = fopen(next, "w");
    if (!f) return false;
    fprintf(f, "# TOTK: Unbound: unlocked achievements\n");
    for (int i = 0; i < ach_count; i++) {
        AchState s;
        ach_state(i, &s);
        if (s.at) fprintf(f, "%s %lld%s\n", ach_defs[i].id, (long long)s.at, s.found ? " found" : "");
        else if (s.held) fprintf(f, "%s held\n", ach_defs[i].id);
    }
    const bool ok = !ferror(f);
    return !fclose(f) && ok && plat_file_replace(next, path);
}

#ifndef ACH_TEST
// ---- cheats

// What makes the game easier, away from its default. The displays, the wardrobe and the like in the same section of the
// settings are no cheats.
static bool cheat_setting(const CfgMeta *m) {
    static const char *const kStarts[] = {"CHEAT_", "SPEED_", "GRAVITY_", "STAMINA_FREE_"};
    static const char *const kNames[] = {"FREE_AUTOBUILD", "DURABILITY_MULT", "DAMAGE_TAKEN", "HEALTH_REGEN", "DROP_COPIES",
                                         "MOON_JUMP", "GLIDER_FLOAT", "STAMINA_DRAIN", "STAMINA_RECOVERY", "MAP_TRAVEL"};
    for (int i = 0; i < COUNT(kStarts); i++)
        if (!strncmp(m->key, kStarts[i], strlen(kStarts[i]))) return true;
    for (int i = 0; i < COUNT(kNames); i++)
        if (!strcmp(m->key, kNames[i])) return true;
    return false;
}

static bool settings_cheat(void) {
    static unsigned seen;
    static bool known, any;
    const unsigned version = cfg_set_version();
    if (known && version == seen) return any;
    any = false;
    for (int i = 0; cfg_meta_at(i) && !any; i++) {
        const CfgMeta *m = cfg_meta_at(i);
        char name[80];
        if (!m->def || !*m->def || !cheat_setting(m)) continue;
        snprintf(name, sizeof name, "TOTK_%s", m->key);
        any = strcmp(cfg_value(name), m->def) != 0;
    }
    known = true, seen = version;
    return any;
}

static bool cheating_now(void) {
    if (settings_cheat() || spawner_alive_asked() > 0) return true;
    for (int i = 0; i < cheats_count(); i++)
        if (cheats_on(i)) return true;
    return false;
}

// ---- the thread

static void show_asked(void) {   // TOTK_ACH_TEST=<id>,<id>: their pop-ups, without unlocking them
    const char *ids = cfg_get("TOTK_ACH_TEST");
    for (int i = 0; ids && i < ach_count; i++) {
        const char *at = strstr(ids, ach_defs[i].id);
        const size_t n = strlen(ach_defs[i].id);
        if (at && (at == ids || at[-1] == ',') && (!at[n] || at[n] == ',')) ach_note_push(ACH_NOTE_UNLOCKED, i);
    }
}

static void run(void *unused) {
    (void)unused;
    char path[1024];
    snprintf(path, sizeof path, "%s/achievements.txt", rt_config()->profile);
    const bool readable = ach_file_read(path);
    if (!readable) rt_log("achievements: %s cannot be read; it is left alone and nothing is saved in this run", path);
    rt_log("achievements: on, %d of %d unlocked", ach_unlocked(), ach_count);
    uint32_t loads = fs_save_load_count();
    uint64_t wait_until = plat_now_ns() + LOAD_NS, cheat_until = 0;
    bool asked = false, unsaved = false;
    for (;; plat_sleep_ms(LOOK_MS)) {
        const uint64_t now = plat_now_ns();
        if (!cfg_bool("TOTK_ACHIEVEMENTS")) {
            ach_look_afresh();
            continue;
        }
        if (cheating_now()) cheat_until = now + CHEAT_NS, atomic_store(&cheated, 1);
        const bool cheating = now < cheat_until && cfg_bool("TOTK_ACH_PAUSE_CHEATS");
        atomic_store(&paused, cheating);
        if (atomic_exchange(&reset_asked, 0)) {
            plat_mutex_lock(&lock);
            memset(S.state, 0, sizeof S.state);
            S.looked = false;
            plat_mutex_unlock(&lock);
            unsaved = true;
        }
        if (fs_save_load_count() != loads) {
            loads = fs_save_load_count(), wait_until = now + LOAD_NS;
            ach_look_afresh();
            ach_rewards_afresh();
        }
        if (now >= wait_until && frame_step_world_us() >= 0 && ach_live_ready()) {
            if (!asked) asked = true, show_asked();
            unsaved |= ach_look(ach_live_read, cheating, (int64_t)time(NULL));
            if (cfg_bool("TOTK_ACH_REWARDS") && !cheating) ach_rewards_look(ach_live_read);
        }
        if (unsaved && readable && ach_file_write(path)) unsaved = false;
    }
}

void ach_frame(void) {
    static bool started;
    if (started || !cfg_bool("TOTK_ACHIEVEMENTS")) return;
    started = true;
    if (!plat_thread_spawn(run, NULL, "achievements", 0)) rt_log("achievements: no thread; they stay as they are");
}
#endif
