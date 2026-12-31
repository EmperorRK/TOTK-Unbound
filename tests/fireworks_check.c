// The fireworks (runtime/fireworks.c) without the game or a GPU: launches come at the set pace, every burst lights the
// ground and bangs once, a pause holds the show, and a far or removed spot is quiet. Built and run by fireworks_check.py.
//     fireworks_check dump <seconds>   one line a shell in the air then: x y z leanx leanz age radius r g b type seed
//     fireworks_check sound            30 s of the show as 16-bit stereo at 48 kHz on stdout
#include "fireworks.c"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

static Emitter spot[MAX_EMITTERS];
static int spots;
static int friends;
static double friend_clock;   // a friend's show clock less ours
int coop_fireworks_any(void) { return friends; }
int coop_fireworks_list(CoopFirework *out, int cap, double clock) { return friends && cap ? (out[0] = (CoopFirework){spot[0], clock + friend_clock}, 1) : 0; }
int vk_emitters_wanted(void) { return spots > 0; }
int vk_emitters_list(Emitter out[MAX_EMITTERS]) { return memcpy(out, spot, sizeof spot), spots; }
void plat_mutex_lock(PlatMutex *m) { (void)m; }
void plat_mutex_unlock(PlatMutex *m) { (void)m; }

static const float cam[3] = {0, 2, 60}, right[3] = {1, 0, 0};
static FwShell shell[FW_SHELLS];

static double loudness(float seconds) {   // of what the renderer adds
    static float l[240], r[240];
    float *rows[2] = {l, r};
    double sum = 0;
    for (int i = 0; i < (int)(seconds * 200); i++) {
        memset(l, 0, sizeof l), memset(r, 0, sizeof r);
        fireworks_mix(rows, 2, 240, 48000, 1.0f);
        for (int k = 0; k < 240; k++) {
            assert(isfinite(l[k]) && fabsf(l[k]) < 4.0f);
            sum += (double)(l[k] * l[k] + r[k] * r[k]);
        }
    }
    return sum;
}

int main(int argc, char **argv) {
    spot[0] = (Emitter){.pos = {0, 0, 0}, .reach = 4, .amount = 100, .used = 1, .kind = PART_FIREWORK, .serial = 1};
    spots = 1;
    if (argc > 2) {
        spot[0].amount = 300;
        const int n = fireworks_step(atof(argv[2]), cam, right, shell);
        for (int i = 0; i < n; i++)
            printf("%f %f %f %f %f %f %f %f %f %f %d %u\n", (double)shell[i].burst[0], (double)shell[i].burst[1],
                   (double)shell[i].burst[2], (double)shell[i].lean[0], (double)shell[i].lean[1], (double)shell[i].age,
                   (double)shell[i].radius, (double)shell[i].rgb[0], (double)shell[i].rgb[1], (double)shell[i].rgb[2],
                   shell[i].type, shell[i].seed);
        return 0;
    }
    if (argc > 1) {
#ifdef _WIN32
        _setmode(_fileno(stdout), _O_BINARY);
#endif
        static float l[240], r[240];
        float *rows[2] = {l, r};
        for (int i = 0; i < 6000; i++) {
            fireworks_step(0.005, cam, right, shell);
            memset(l, 0, sizeof l), memset(r, 0, sizeof r);
            fireworks_mix(rows, 2, 240, 48000, 1.0f);
            for (int k = 0; k < 240; k++) {
                int16_t s[2] = {(int16_t)(fmaxf(-1, fminf(1, l[k])) * 32767), (int16_t)(fmaxf(-1, fminf(1, r[k])) * 32767)};
                fwrite(s, sizeof s, 1, stdout);
            }
        }
        return 0;
    }

    // 240 s at 60 and at 30 fps: the same number of bursts, one bang each, about one every 2.4 s
    uint32_t bangs[2], types = 0;
    int lit_frames = 0;
    for (int run = 0; run < 2; run++) {
        const uint32_t before = ring.in;
        show_clock = 0;
        for (int i = 0; i < 240 * (run ? 30 : 60); i++) {
            const int n = fireworks_step(run ? 1 / 30.0 : 1 / 60.0, cam, right, shell);
            for (int k = 0; k < n; k++) {
                types |= 1u << shell[k].type;
                assert(shell[k].age >= 0 && shell[k].age < LIFE && shell[k].burst[1] > 20);
            }
            FwLight l[FW_LIGHTS];
            lit_frames += fireworks_lights(l) > 0;
            ring.out = ring.in;
        }
        bangs[run] = ring.in - before;
    }
    assert(bangs[0] >= 98 && bangs[0] <= 101 && abs((int)bangs[0] - (int)bangs[1]) <= 1);
    assert(types == (1u << FW_TYPES) - 1 && lit_frames > 0);

    // a pause: the same shells at the same age, no new bang
    const int n = fireworks_step(0, cam, right, shell);
    const FwShell was = shell[0];
    const uint32_t in = ring.in;
    assert(fireworks_step(0, cam, right, shell) == n && !memcmp(&was, &shell[0], sizeof was) && ring.in == in);

    // it can be heard, but only once the sound has come the way
    while (ring.in == ring.out) fireworks_step(1 / 60.0, cam, right, shell);
    assert(loudness(0.1f) == 0 && loudness(3) > 1);
    assert(loudness(3) == 0);

    // the most there can be, all at once
    for (int i = 0; i < MAX_EMITTERS; i++) spot[i] = spot[0], spot[i].amount = 300, spot[i].serial = (uint32_t)i + 1;
    spots = MAX_EMITTERS;
    for (int i = 0; i < 600; i++) assert(fireworks_step(1 / 60.0, cam, right, shell) <= FW_SHELLS);
    loudness(1);

    // far away, or taken away
    const float far_cam[3] = {FW_FAR + 10, 0, 0};
    assert(!fireworks_step(1 / 60.0, far_cam, right, shell) && !fireworks_on());
    fireworks_step(1 / 60.0, cam, right, shell);
    assert(fireworks_on());
    spots = 0;
    assert(!fireworks_on());

    // a friend's show with our clock is the one we would see ourselves
    static FwShell theirs[FW_SHELLS];
    spots = 1, spot[0].amount = 100;
    int ours = fireworks_step(0, cam, right, shell);
    spots = 0, friends = 1;
    assert(ours && fireworks_step(0, cam, right, theirs) == ours && !memcmp(shell, theirs, sizeof shell[0] * (size_t)ours) && fireworks_on());
    friend_clock = 100;
    assert(fireworks_step(0, cam, right, theirs) && memcmp(shell, theirs, sizeof shell[0]));
    puts("fireworks: all checks pass");
    return 0;
}
