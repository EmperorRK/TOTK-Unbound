// Fireworks from the placed emitters: when each shell goes up, what it is, the light its burst throws on the ground and
// the bang. The sparks themselves are drawn by vk_particles.c and shaders/particles_vs.vert.
//
// A shell follows from its spot's number and its place in the spot's row of launches alone, so nothing is kept but the
// clock. That clock takes the game's own step: a pause holds the show and slow motion slows it. The bang is made here
// (noise and a falling tone, no recording) and leaves for the sound renderer through a ring, with the time the sound
// needs to the camera as its delay.
#include "fireworks.h"

#include <math.h>
#include <stdatomic.h>
#include <string.h>

#include "coop_fireworks.h"
#include "platform/platform.h"
#include "vk_emitters.h"
#include "vk_particles.h"

#define EVERY 2.4                  // s between two launches at 100 %
#define EVERY_LEAST 0.8            // and at 300 %
#define LIFE 6.0                   // s from a launch until nothing of the shell is left
#define FLASH 0.9f                 // s the burst lights the ground
#define GROUND_LIGHT 0.9f          // the light on the ground below a burst, in the scene colour's units
#define SOUND_SPEED 340.0f
#define TAU 6.28318531f

enum { BANGS = 64, VOICES = 24 };

typedef struct { float delay, left, right, crackle; } Bang;   // delay in s; the two sides' loudness

static double show_clock;          // the planning thread's alone
static _Atomic int64_t shown_ms;   // the same for the others
static _Atomic int near_shows;
static struct { PlatMutex lock; int n; FwLight l[FW_LIGHTS]; } lit = {.lock = PLAT_MUTEX_INIT};
static struct { Bang b[BANGS]; _Atomic uint32_t in, out; } ring;   // one writer (planning), one reader (sound)

static const float palette[][3] = {
    {1.0f, 0.10f, 0.06f}, {0.10f, 1.0f, 0.16f}, {0.12f, 0.28f, 1.0f}, {1.0f, 0.55f, 0.12f},
    {0.62f, 0.14f, 1.0f}, {0.15f, 0.85f, 1.0f}, {1.0f, 0.18f, 0.48f}, {1.0f, 0.90f, 0.72f},
};
static const float gold[3] = {1.0f, 0.62f, 0.12f};

static uint32_t mix32(uint32_t v) {
    v ^= v >> 16, v *= 0x7feb352du, v ^= v >> 15, v *= 0x846ca68bu;
    return v ^ v >> 16;
}
static float unit(uint32_t seed, uint32_t which) { return (float)(mix32(seed + which * 0x9e3779b9u) >> 8) / 16777216.0f; }

float fireworks_height(float radius) { return 20.0f + 2.5f * radius; }

static void shell_of(const Emitter *e, int64_t number, double age, FwShell *s) {
    const uint32_t seed = mix32(e->serial * 7919u + (uint32_t)number);
    const float pick = unit(seed, 1), turn = TAU * unit(seed, 2);
    s->type = pick < 0.38f ? FW_PEONY : pick < 0.55f ? FW_RING : pick < 0.73f ? FW_WILLOW : pick < 0.89f ? FW_CRACKLE : FW_TRIFORCE;
    s->radius = e->reach * 4.5f * (0.75f + 0.35f * unit(seed, 3));
    const float height = fireworks_height(s->radius), lean = height * 0.25f * unit(seed, 4);
    s->lean[0] = cosf(turn) * lean, s->lean[1] = sinf(turn) * lean;
    s->burst[0] = e->pos[0] + s->lean[0], s->burst[1] = e->pos[1] + height, s->burst[2] = e->pos[2] + s->lean[1];
    const uint32_t colour = mix32(seed + 5) % (sizeof palette / sizeof palette[0]);
    memcpy(s->rgb, s->type == FW_WILLOW || s->type == FW_TRIFORCE ? gold : palette[colour], sizeof s->rgb);
    s->age = (float)age, s->seed = seed & 0xffff;
}

static void send_bang(const FwShell *s, const float cam[3], const float right[3]) {
    const uint32_t in = atomic_load_explicit(&ring.in, memory_order_relaxed);
    if (in - atomic_load_explicit(&ring.out, memory_order_acquire) >= BANGS) return;
    const float d[3] = {s->burst[0] - cam[0], s->burst[1] - cam[1], s->burst[2] - cam[2]};
    const float far = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) + 0.01f;
    const float side = (d[0] * right[0] + d[1] * right[1] + d[2] * right[2]) / far;
    const float loud = 0.55f * sqrtf(s->radius / 18.0f) / (1.0f + far / 90.0f);
    ring.b[in % BANGS] = (Bang){far / SOUND_SPEED, loud * sqrtf(0.5f - 0.35f * side), loud * sqrtf(0.5f + 0.35f * side),
                                s->type == FW_CRACKLE ? 1.0f : 0.0f};
    atomic_store_explicit(&ring.in, in + 1, memory_order_release);
}

int fireworks_step(double dt, const float cam[3], const float right[3], FwShell out[FW_SHELLS]) {
    CoopFirework e[MAX_EMITTERS + COOP_FIREWORKS];   // ours, then the other players'
    Emitter own[MAX_EMITTERS];
    int spots = vk_emitters_list(own);
    FwLight light[FW_LIGHTS];
    int n = 0, lights = 0, near = 0;
    show_clock += dt;
    atomic_store(&shown_ms, (int64_t)(show_clock * 1000.0));
    for (int i = 0; i < spots; i++) e[i] = (CoopFirework){own[i], show_clock};
    spots += coop_fireworks_list(e + spots, COOP_FIREWORKS, show_clock);
    for (int i = 0; i < spots; i++) {
        const Emitter *w = &e[i].e;
        if (w->kind != PART_FIREWORK) continue;
        const float x = w->pos[0] - cam[0], y = w->pos[1] - cam[1], z = w->pos[2] - cam[2];
        if (x * x + y * y + z * z > FW_FAR * FW_FAR) continue;
        near++;
        const double every = fmax(EVERY * 100.0 / (double)w->amount, EVERY_LEAST);
        const double now = e[i].clock + (double)unit(w->serial, 9) * every;   // two spots do not fire as one
        const int64_t last = (int64_t)floor(now / every), first = (int64_t)floor((now - LIFE) / every) - 1;
        for (int64_t k = first < 0 ? 0 : first; k <= last && n < FW_SHELLS; k++) {
            const double age = now - ((double)k + 0.6 * (double)unit(w->serial + (uint32_t)k * 31u, 8)) * every;
            if (age < 0.0 || age >= LIFE) continue;
            FwShell *s = &out[n++];
            shell_of(w, k, age, s);
            const float since = s->age - FW_RISE;
            if (since >= 0.0f && (double)since < dt) send_bang(s, cam, right);
            if (since < 0.0f || since >= FLASH || lights == FW_LIGHTS) continue;
            const float fade = (1.0f - since / FLASH) * (1.0f - since / FLASH), h = fminf(fireworks_height(s->radius), 80.0f);
            FwLight *l = &light[lights++];
            memcpy(l->pos, s->burst, sizeof l->pos);
            l->reach = h * 3.0f;
            // wlight.comp divides by 1 + (distance / 2)^2: undone for the ground straight below
            for (int c = 0; c < 3; c++) l->rgb[c] = s->rgb[c] * fade * GROUND_LIGHT * (1.0f + h * h / 4.0f);
        }
    }
    plat_mutex_lock(&lit.lock);
    lit.n = lights;
    memcpy(lit.l, light, sizeof light[0] * (size_t)lights);
    plat_mutex_unlock(&lit.lock);
    atomic_store(&near_shows, near);
    return n;
}

double fireworks_clock(void) { return (double)atomic_load(&shown_ms) / 1000.0; }

int fireworks_on(void) { return atomic_load(&near_shows) > 0 && (vk_emitters_wanted() || coop_fireworks_any()); }

int fireworks_lights(FwLight out[FW_LIGHTS]) {
    if (!fireworks_on()) return 0;
    plat_mutex_lock(&lit.lock);
    const int n = lit.n;
    memcpy(out, lit.l, sizeof lit.l[0] * (size_t)n);
    plat_mutex_unlock(&lit.lock);
    return n;
}

// ---- the bang, on the sound renderer's thread

typedef struct {
    Bang b;
    float t, low, lower, phase, pop;   // t: s since it reached the ear, below 0 on its way
    int used;
} Voice;

void fireworks_mix(float *const *rows, int channels, int frames, int rate, float gain) {
    static Voice voice[VOICES];
    static uint32_t noise = 1;
    uint32_t at = atomic_load_explicit(&ring.out, memory_order_relaxed);
    const uint32_t in = atomic_load_explicit(&ring.in, memory_order_acquire);
    for (; at != in; at++)
        for (int i = 0; i < VOICES; i++)
            if (!voice[i].used) {
                voice[i] = (Voice){.b = ring.b[at % BANGS], .t = -ring.b[at % BANGS].delay, .used = 1};
                break;
            }
    atomic_store_explicit(&ring.out, at, memory_order_release);
    if (channels < 2 || rate <= 0) return;
    const float step = 1.0f / (float)rate;
    for (int i = 0; i < VOICES; i++) {
        Voice *v = &voice[i];
        if (!v->used) continue;
        for (int f = 0; f < frames; f++, v->t += step) {
            const float t = v->t;
            if (t < 0.0f) continue;
            noise = noise * 1664525u + 1013904223u;
            const float white = (float)(int32_t)noise / 2147483648.0f;
            // a thump that falls in pitch, and noise that loses its bright part first and rolls away
            v->low += (white - v->low) * (0.02f + 0.30f * expf(-t * 22.0f));
            v->lower += (v->low - v->lower) * 0.25f;
            v->phase += (38.0f + 70.0f * expf(-t * 14.0f)) * step;
            float s = 0.9f * sinf(TAU * v->phase) * expf(-t * 5.5f) + 2.2f * v->lower * expf(-t * 2.6f);
            if (v->b.crackle > 0.0f && t > 0.45f) {   // sparks popping one by one
                if ((noise >> 8) % (uint32_t)rate < 70u) v->pop = 1.0f;
                s += 0.35f * v->pop * white * fmaxf(1.0f - (t - 0.45f) / 1.5f, 0.0f);
                v->pop *= 1.0f - 700.0f * step;
            }
            s *= gain * fminf(t * 400.0f, 1.0f);
            rows[0][f] += s * v->b.left, rows[1][f] += s * v->b.right;
        }
        if (v->t > 2.4f) v->used = 0;
    }
}
