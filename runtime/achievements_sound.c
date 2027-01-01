// The achievements' chime (achievements.h): four rising bell notes made from sine waves, so nothing of the game is shipped.
// It goes into the port's own sound output and follows its device and master volume.
#include "achievements.h"

#include <math.h>
#include <stdatomic.h>

static const struct { float start, freq, amp; } kNotes[] = {
    {0.00f, 587.33f, 0.16f}, {0.09f, 880.00f, 0.17f}, {0.18f, 1174.66f, 0.18f}, {0.27f, 1479.98f, 0.15f},
};
#define LENGTH_S 1.6f

static _Atomic int asked;

void ach_sound_play(void) { atomic_store(&asked, 1); }

static float chime(float t) {
    float v = 0;
    for (int i = 0; i < (int)(sizeof kNotes / sizeof *kNotes); i++) {
        const float s = t - kNotes[i].start;
        if (s < 0) continue;
        const float turn = 6.2831853f * kNotes[i].freq * s;
        v += kNotes[i].amp * fminf(s / 0.012f, 1) * expf(-4.5f * s) * (0.82f * sinf(turn) + 0.18f * sinf(2 * turn));
    }
    return v * fminf((LENGTH_S - t) / 0.1f, 1);
}

void ach_sound_mix(float *left, float *right, int n, int rate, float gain) {
    static int64_t at = -1;   // samples since it began, -1 silent
    if (atomic_load_explicit(&asked, memory_order_relaxed)) atomic_store(&asked, 0), at = 0;
    if (at < 0) return;
    for (int i = 0; i < n; i++, at++) {
        const float t = (float)at / (float)rate;
        if (t >= LENGTH_S) {
            at = -1;
            return;
        }
        const float v = chime(t) * gain;
        left[i] += v, right[i] += v;
    }
}
