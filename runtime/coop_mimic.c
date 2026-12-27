// ZGW chest mimic animation sync (coop_mimic.h).
//
// Each Enemy_ZGW_ChestMimic runs the game's animation controller (actor -> +0x228 -> +0x40 -> +0x18 -> +0x18). At the
// anim_player hand-over (main+0x441998, anim_player.c at_hand_over) the controller holds its active skeletal and material clips
// for the frame. When a local mimic leaves its closed idle (CloseWait / MimicWait / Wait), this module captures its active clip
// index and frame and sends them as "i m" lines at ~30 Hz along with its position and rotation. Other games match the mimic
// (by map place, owner enemy id, or position within 3 m), apply its facing, and substitute the clip and smoothly-advanced frame
// into its controller list.
#include "coop_mimic.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "coop_actors.h"
#include "coop_foes.h"
#include "coop_game.h"
#include "coop_items.h"
#include "coop_math.h"
#include "coop_pins.h"
#include "coop_player.h"
#include "host.h"
#include "platform/platform.h"

#define MIMIC_NAME "Enemy_ZGW_ChestMimic"
#define LIST_CAP 0x300u
#define CLIP_FPS 30.0f
#define SEND_S 0.033
#define REMOTE_EXPIRE_S 1.2
#define LOCAL_HOLD_S 0.5
#define MATCH_M 3.0f

enum { SLOTS = 32, REMOTES = 16 };
enum { F_DONE = 0x40, F_SKIP = 0x80, F_OVER = 0x100, F_ADDED = 0x400, F_SAME = 0x800 };

typedef struct {
    uint16_t clip;
    int16_t unk02;
    float weight, ratio, unk0c, frame;
    uint32_t unk14;
    uint16_t flags, event;
    int8_t slot, result, unk1e, unk1f;
    uint64_t owner, unk28;
    uint16_t kind, unk32;
    int16_t bone;
    int8_t blend, unk37;
    float frames, unk3c, unk40, unk44;
} Entry;
_Static_assert(sizeof(Entry) == 0x48 && offsetof(Entry, kind) == 0x30, "the game's entry layout");

typedef struct {
    uint64_t actor, ctl, place, orig_id;
    CoopRef ref;
    float pos[3], turn[9];
    // captured locally in coop_mimic_list
    int local_active, local_sk_clip, local_mt_clip;
    float local_sk_frame, local_mt_frame;
    double local_seen;
    // send throttling
    int sent_active, sent_sk_clip;
    double sent_at;
    // remote playback
    int remote_active, remote_from, remote_fresh;
    uint32_t remote_seq;
    int remote_sk_clip, remote_mt_clip;
    float remote_sk_frame, remote_mt_frame;
    double remote_at;
    int play_sk_clip, play_mt_clip;
    float play_sk_frame, play_mt_frame;
    int64_t play_us;
    Entry sk_entry, mt_entry;   // persistent per slot: read by the game until the actor's next step
} Slot;

typedef struct {
    int from, active;
    uint32_t seq;
    uint64_t key, place;
    CoopSpot at;
    int sk_clip, mt_clip;
    float sk_frame, mt_frame;
    double came;
} Remote;

static PlatMutex lock = PLAT_MUTEX_INIT;
static Slot slots[SLOTS];
static volatile uint64_t slot_ctl[SLOTS];   // atomic fast-path filter for animation job threads
static volatile int busy;                   // atomic: at least one mimic slot is live
static Remote remotes[REMOTES];

#define RD(T, a) (*(volatile T *)(uintptr_t)(a))

static double wall(void) { return (double)plat_now_ns() / 1e9; }
static float apart(const float a[3], const float b[3]) { return hypotf(hypotf(a[0] - b[0], a[1] - b[1]), a[2] - b[2]); }

static uint64_t controller_of(uint64_t actor) {
    uint64_t p = coop_object(actor) ? coop_get64(actor + 0x228) : 0;
    p = coop_object(p) ? coop_get64(p + 0x40) : 0;
    p = coop_object(p) ? coop_get64(p + 0x18) : 0;
    p = coop_object(p) ? coop_get64(p + 0x18) : 0;
    return coop_object(p) ? p : 0;
}

static uint64_t tables_of(uint64_t ctl) {
    uint64_t reg = coop_get64(ctl + 0x28), in = coop_object(reg) ? coop_get64(reg + 8) : 0;
    uint64_t t = coop_object(in) ? coop_get64(in + 0x40) : 0;
    return coop_object(t) ? t : 0;
}

static const char *clip_name(uint64_t t, unsigned i) {
    uint64_t arr = coop_get64(t + 0x98);
    if (!coop_object(arr)) return "";
    uint64_t entry = coop_get64(arr + (uint64_t)i * 0x28);
    if (!coop_object(entry)) return "";
    uint64_t res = coop_get64(entry);
    if (!coop_object(res)) return "";
    uint64_t str = coop_get64(res + 8);
    return coop_object(str) ? (const char *)(uintptr_t)(str + 2) : "";
}

static float clip_frames(uint64_t t, unsigned i) {
    uint64_t arr = coop_get64(t + 0x98);
    uint64_t entry = coop_object(arr) ? coop_get64(arr + (uint64_t)i * 0x28) : 0;
    uint64_t res = coop_object(entry) ? coop_get64(entry) : 0;
    return coop_object(res) ? (float)RD(int32_t, res + 0x40) : 0;
}

static float material_frames(uint64_t t, unsigned i) {
    uint64_t arr = coop_get64(t + 0xa8);
    uint64_t entry = coop_object(arr) ? coop_get64(arr + (uint64_t)i * 0x18) : 0;
    uint64_t res = coop_object(entry) ? coop_get64(entry) : 0;
    return coop_object(res) ? (float)RD(int32_t, res + 0x58) : 0;
}

static int is_idle_clip(const char *name) {
    if (!name || !*name) return 1;
    return !strcmp(name, "CloseWait") || !strcmp(name, "MimicWait") || !strcmp(name, "Wait") ||
           !strcmp(name, "Close_fsp") || !strcmp(name, "cmd_Wait");
}

static int is_loop_clip(const char *name) {
    return name && (strstr(name, "Loop") != NULL || strstr(name, "Chew") != NULL || strstr(name, "Wait") != NULL);
}

static const Entry *main_entry(uint64_t list, int slot) {
    uint32_t n = RD(uint32_t, list);
    uint64_t ptr = RD(uint64_t, list + 8);
    if (!coop_object(ptr) || n > LIST_CAP) return NULL;
    const uint64_t *at = (const uint64_t *)(uintptr_t)ptr;
    const Entry *best = NULL;
    for (uint32_t i = 0; i < n; i++) {
        if (!coop_object(at[i])) continue;
        const Entry *e = (const Entry *)(uintptr_t)at[i];
        if (e->slot != slot || (e->flags & F_ADDED)) continue;
        int over = best ? (best->flags & F_OVER) - (e->flags & F_OVER) : 1;
        if (over > 0 || (!over && e->weight > best->weight)) best = e;
    }
    return best;
}

static void put_slot0(uint64_t list, const Entry *mine) {
    uint32_t n = RD(uint32_t, list), kept = 0;
    uint64_t ptr = RD(uint64_t, list + 8);
    if (!coop_object(ptr) || n > LIST_CAP) return;
    uint64_t *at = (uint64_t *)(uintptr_t)ptr;
    for (uint32_t i = 0; i < n; i++) {
        const Entry *e = (const Entry *)(uintptr_t)at[i];
        if (!coop_object(at[i]) || e->slot == 0 || e == mine) continue;
        at[kept++] = at[i];
    }
    if (kept < LIST_CAP) at[kept++] = (uint64_t)(uintptr_t)mine;
    RD(uint32_t, list) = kept;
}

static void wake_anim_hook(void) {
    static int set = -2;
    if (set == -2) set = rt_patch_set("anim_player");
    if (set >= 0 && !rt_patch_enabled(set)) rt_patch_switch(set, 1);
}

// ---- network line

void coop_mimic_line(int player, uint64_t key, const char *rest) {
    if (player < 0 || player >= COOP_PLAYERS || !coop_same_place(player)) return;
    unsigned long long place = 0;
    CoopSpot at;
    int sk_clip = -1, mt_clip = -1, active = 0;
    float sk_frame = 0, mt_frame = 0;
    if (sscanf(rest, " %llx %f %f %f %f %f %f %f %d %f %d %f %d",
               &place, &at.p[0], &at.p[1], &at.p[2], &at.q[0], &at.q[1], &at.q[2], &at.q[3],
               &sk_clip, &sk_frame, &mt_clip, &mt_frame, &active) != 13) return;
    if (!isfinite(at.p[0] + at.p[1] + at.p[2] + at.q[0] + at.q[1] + at.q[2] + at.q[3] + sk_frame + mt_frame)) return;
    if (sk_clip < -1 || sk_clip > 0x7fff || mt_clip < -1 || mt_clip > 0x7fff) return;
    double t = wall();
    plat_mutex_lock(&lock);
    int row = 0;
    for (int i = 0; i < REMOTES; i++) {
        if (remotes[i].from == player && ((place && remotes[i].place == place) || (!place && remotes[i].key == key))) {
            row = i;
            break;
        }
        if (remotes[i].came < remotes[row].came) row = i;
    }
    uint32_t seq = remotes[row].seq + 1;
    remotes[row] = (Remote){
        .from = player, .active = active != 0, .seq = seq, .key = key, .place = place,
        .at = at, .sk_clip = sk_clip, .mt_clip = mt_clip, .sk_frame = sk_frame, .mt_frame = mt_frame, .came = t,
    };
    plat_mutex_unlock(&lock);
}

void coop_mimic_left(void) {
    plat_mutex_lock(&lock);
    memset(remotes, 0, sizeof remotes);
    for (int i = 0; i < SLOTS; i++) {
        slots[i].remote_active = 0;
        slots[i].sent_active = 0;
    }
    plat_mutex_unlock(&lock);
}

// ---- animation thread hook (called from anim_player.c at_hand_over)

void coop_mimic_list(uint64_t ctl) {
    if (!__atomic_load_n(&busy, __ATOMIC_ACQUIRE) || !ctl) return;
    int idx = -1;
    for (int i = 0; i < SLOTS; i++) {
        if (__atomic_load_n(&slot_ctl[i], __ATOMIC_ACQUIRE) == ctl) { idx = i; break; }
    }
    if (idx < 0) return;

    uint64_t t = tables_of(ctl), list = coop_get64(ctl + 0xf8);
    if (!t || !coop_object(list) || RD(uint32_t, list) > LIST_CAP || RD(uint32_t, list + 0x10) > LIST_CAP) return;
    uint32_t sk_n = RD(uint32_t, t + 0x90), mt_n = RD(uint32_t, t + 0xa0);
    if (sk_n > 0x7fff) return;

    double now = wall();
    int64_t us = frame_step_world_us();

    plat_mutex_lock(&lock);
    Slot *s = &slots[idx];
    if (s->ctl != ctl || !s->actor) { plat_mutex_unlock(&lock); return; }

    if (s->remote_active && now - s->remote_at <= REMOTE_EXPIRE_S) {
        if (s->remote_fresh) {
            s->play_sk_clip = s->remote_sk_clip;
            s->play_sk_frame = s->remote_sk_frame;
            s->play_mt_clip = s->remote_mt_clip;
            s->play_mt_frame = s->remote_mt_frame;
            s->remote_fresh = 0;
        } else {
            float dt = us > s->play_us && us - s->play_us < 250000 ? (float)(us - s->play_us) / 1e6f : 0;
            s->play_sk_frame += dt * CLIP_FPS;
            s->play_mt_frame += dt * CLIP_FPS;
        }
        s->play_us = us;

        if (s->play_sk_clip >= 0 && (uint32_t)s->play_sk_clip < sk_n) {
            const Entry *like = main_entry(list, 0);
            if (like) {
                float frames = clip_frames(t, (unsigned)s->play_sk_clip);
                const char *cname = clip_name(t, (unsigned)s->play_sk_clip);
                if (s->play_sk_frame < 0) s->play_sk_frame = 0;
                if (frames > 0 && s->play_sk_frame > frames)
                    s->play_sk_frame = is_loop_clip(cname) ? fmodf(s->play_sk_frame, frames) : frames;
                s->sk_entry = *like;
                s->sk_entry.clip = (uint16_t)s->play_sk_clip;
                s->sk_entry.weight = 1.0f;
                s->sk_entry.frames = frames;
                s->sk_entry.frame = s->play_sk_frame;
                s->sk_entry.ratio = frames > 0 ? s->play_sk_frame / frames : 0;
                s->sk_entry.flags &= (uint16_t)~(F_DONE | F_SKIP | F_ADDED | F_SAME);
                s->sk_entry.slot = 0;
                s->sk_entry.bone = -1;
                s->sk_entry.blend = -1;
                put_slot0(list, &s->sk_entry);
            }
        }
        if (s->play_mt_clip >= 0 && mt_n <= 0x7fff && (uint32_t)s->play_mt_clip < mt_n) {
            uint32_t mn = RD(uint32_t, list + 0x10);
            uint64_t mptr = RD(uint64_t, list + 0x18);
            if (coop_object(mptr) && mn <= LIST_CAP) {
                uint64_t *mat = (uint64_t *)(uintptr_t)mptr;
                for (uint32_t i = 0; i < mn; i++) {
                    if (!coop_object(mat[i])) continue;
                    const Entry *me = (const Entry *)(uintptr_t)mat[i];
                    if (me->kind != 1) continue;
                    float mf = material_frames(t, (unsigned)s->play_mt_clip);
                    if (s->play_mt_frame < 0) s->play_mt_frame = 0;
                    if (mf > 0 && s->play_mt_frame > mf) s->play_mt_frame = fmodf(s->play_mt_frame, mf);
                    s->mt_entry = *me;
                    s->mt_entry.clip = (uint16_t)s->play_mt_clip;
                    s->mt_entry.frame = s->play_mt_frame;
                    s->mt_entry.ratio = mf > 0 ? s->play_mt_frame / mf : 0;
                    s->mt_entry.flags &= (uint16_t)~(F_DONE | F_SAME);
                    mat[i] = (uint64_t)(uintptr_t)&s->mt_entry;
                    break;
                }
            }
        }
        s->local_active = 0;
    } else {
        const Entry *e = main_entry(list, 0);
        int sk_clip = e && e->clip < sk_n ? (int)e->clip : -1;
        float sk_frame = e ? e->frame : 0;
        const char *cname = sk_clip >= 0 ? clip_name(t, (unsigned)sk_clip) : "";
        int mt_clip = -1;
        float mt_frame = 0;
        uint32_t mn = RD(uint32_t, list + 0x10);
        uint64_t mptr = RD(uint64_t, list + 0x18);
        if (coop_object(mptr) && mn <= LIST_CAP && mt_n <= 0x7fff) {
            const uint64_t *mat = (const uint64_t *)(uintptr_t)mptr;
            for (uint32_t i = 0; i < mn; i++) {
                if (!coop_object(mat[i])) continue;
                const Entry *me = (const Entry *)(uintptr_t)mat[i];
                if (me->kind == 1 && me->clip < mt_n) { mt_clip = (int)me->clip, mt_frame = me->frame; break; }
            }
        }
        s->local_sk_clip = sk_clip;
        s->local_sk_frame = sk_frame;
        s->local_mt_clip = mt_clip;
        s->local_mt_frame = mt_frame;
        s->local_active = sk_clip >= 0 && !is_idle_clip(cname);
        s->local_seen = now;
    }
    plat_mutex_unlock(&lock);
}

// ---- game thread tick

typedef struct { char line[192]; } OutLine;

static void format_state(OutLine *out, const Slot *s, int me, int active) {
    float q[4];
    if (!quat_from_matrix(s->turn, q)) q[0] = q[1] = q[2] = 0, q[3] = 1;
    uint64_t key = s->place ? s->place : (s->orig_id ? s->orig_id : s->actor);
    snprintf(out->line, sizeof out->line, "i m %d %llx %llx %.3f %.3f %.3f %.4f %.4f %.4f %.4f %d %.2f %d %.2f %d\n",
             me, (unsigned long long)key, (unsigned long long)s->place,
             s->pos[0], s->pos[1], s->pos[2], q[0], q[1], q[2], q[3],
             active ? s->local_sk_clip : -1, active ? s->local_sk_frame : 0.0f,
             active ? s->local_mt_clip : -1, active ? s->local_mt_frame : 0.0f, active);
}

int coop_mimic_busy(uint64_t actor) {
    if (!actor || !__atomic_load_n(&busy, __ATOMIC_ACQUIRE)) return 0;
    double now = wall();
    int res = 0;
    plat_mutex_lock(&lock);
    for (int i = 0; i < SLOTS; i++) {
        if (slots[i].actor != actor) continue;
        res = (slots[i].remote_active && now - slots[i].remote_at <= REMOTE_EXPIRE_S) ||
              (slots[i].local_active && now - slots[i].local_seen <= LOCAL_HOLD_S);
        break;
    }
    plat_mutex_unlock(&lock);
    return res;
}

void coop_mimic_tick(double now, int looked) {
    int me = coop_self();
    if (me < 0) return;
    OutLine out[SLOTS];
    int out_n = 0;

    plat_mutex_lock(&lock);
    // Prune gone mimics and refresh slot list on look frames.
    for (int i = 0; i < SLOTS; i++) {
        if (!slots[i].actor) continue;
        if (!coop_ref(&slots[i].ref)) {
            if (slots[i].sent_active && out_n < SLOTS) format_state(&out[out_n++], &slots[i], me, 0);
            __atomic_store_n(&slot_ctl[i], 0, __ATOMIC_RELEASE);
            memset(&slots[i], 0, sizeof slots[i]);
        }
    }
    if (looked) {
        int n = 0;
        const Foe *foes = coop_foes_here(&n);
        for (int f = 0; f < n; f++) {
            if (strcmp(foes[f].name, MIMIC_NAME)) continue;
            int at = -1, spare = -1;
            for (int i = 0; i < SLOTS; i++) {
                if (slots[i].actor == foes[f].actor) { at = i; break; }
                if (spare < 0 && !slots[i].actor) spare = i;
            }
            if (at < 0 && spare < 0) continue;
            if (at < 0) {
                at = spare;
                memset(&slots[at], 0, sizeof slots[at]);
                slots[at].actor = foes[f].actor;
                coop_ref_set(&slots[at].ref, foes[f].actor);
            }
            slots[at].place = foes[f].place;
            uint64_t cid = coop_foe_copy_id(foes[f].actor);
            if (cid) slots[at].orig_id = cid;
            uint64_t ctl = controller_of(foes[f].actor);
            if (ctl) {
                slots[at].ctl = ctl;
                __atomic_store_n(&slot_ctl[at], ctl, __ATOMIC_RELEASE);
            }
        }
    }

    int any = 0;
    for (int i = 0; i < SLOTS; i++) {
        if (!slots[i].actor) continue;
        any = 1;
        coop_actor_place(slots[i].actor, slots[i].pos);
        coop_actor_turn(slots[i].actor, slots[i].turn);
        uint64_t cid = coop_foe_copy_id(slots[i].actor);
        if (cid) slots[i].orig_id = cid;
        if (!slots[i].ctl) {
            uint64_t ctl = controller_of(slots[i].actor);
            if (ctl) {
                slots[i].ctl = ctl;
                __atomic_store_n(&slot_ctl[i], ctl, __ATOMIC_RELEASE);
            }
        }
        if (slots[i].remote_active && now - slots[i].remote_at > REMOTE_EXPIRE_S) slots[i].remote_active = 0;
    }

    // Match incoming remote mimic animations to local mimic slots.
    for (int r = 0; r < REMOTES; r++) {
        Remote *rem = &remotes[r];
        if (!rem->came || now - rem->came > REMOTE_EXPIRE_S) continue;
        int match = -1;
        float best_d = MATCH_M;
        for (int i = 0; i < SLOTS; i++) {
            Slot *s = &slots[i];
            if (!s->actor) continue;
            if (rem->place && s->place == rem->place) { match = i; break; }
            if (!rem->place && rem->key && (s->actor == rem->key || s->orig_id == rem->key)) { match = i; break; }
            if (!rem->place || !s->place) {
                float d = apart(s->pos, rem->at.p);
                if (d < best_d) best_d = d, match = i;
            }
        }
        if (match < 0) continue;
        Slot *s = &slots[match];
        if (!rem->active) {
            if (s->remote_active && s->remote_from == rem->from) s->remote_active = 0;
            continue;
        }
        // If our own local mimic is not actively capturing, let the remote player drive it.
        if (s->local_active && now - s->local_seen <= LOCAL_HOLD_S && rem->from > me) continue;
        s->remote_active = 1;
        s->remote_from = rem->from;
        s->remote_at = rem->came;
        if (s->remote_seq != rem->seq) {
            s->remote_seq = rem->seq;
            s->remote_sk_clip = rem->sk_clip;
            s->remote_sk_frame = rem->sk_frame;
            s->remote_mt_clip = rem->mt_clip;
            s->remote_mt_frame = rem->mt_frame;
            s->remote_fresh = 1;
        }
        float turn[9];
        quat_to_matrix(rem->at.q, turn);
        coop_pin(s->actor, rem->at.p, turn);
        coop_actor_write(s->actor, rem->at.p, turn);
    }

    // Send local active mimic animation updates (and one active=0 when returning to idle).
    for (int i = 0; i < SLOTS; i++) {
        Slot *s = &slots[i];
        if (!s->actor || s->remote_active) continue;
        int active = s->local_active && now - s->local_seen <= LOCAL_HOLD_S;
        if (active) {
            int changed = !s->sent_active || s->sent_sk_clip != s->local_sk_clip;
            if ((changed || now - s->sent_at >= SEND_S) && out_n < SLOTS) {
                format_state(&out[out_n++], s, me, 1);
                s->sent_active = 1;
                s->sent_sk_clip = s->local_sk_clip;
                s->sent_at = now;
            }
        } else if (s->sent_active && out_n < SLOTS) {
            format_state(&out[out_n++], s, me, 0);
            s->sent_active = 0;
            s->sent_sk_clip = -1;
            s->sent_at = now;
        }
    }

    __atomic_store_n(&busy, any, __ATOMIC_RELEASE);
    plat_mutex_unlock(&lock);
    for (int i = 0; i < out_n; i++) coop_items_say("%s", out[i].line);
    if (any) wake_anim_hook();
}
