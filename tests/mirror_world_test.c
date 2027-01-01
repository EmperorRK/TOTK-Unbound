// The mirrored world's controls (runtime/mirror_world.c) and the step on HUD panes (runtime/mirror_hud.h). Build and run: CONTRIBUTING.md, "Checks by what you changed".
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "mirror_hud.h"
#include "mirror_world.h"

static int on, over, fails;
static unsigned version = 1;
unsigned cfg_version(void) { return version; }
int cfg_bool(const char *key) { return !strcmp(key, "TOTK_MIRROR_WORLD") && on; }
int menu_ui_over(void) { return over; }

#define CHECK(c) do { if (!(c)) fails++, printf("FAIL line %d: %s\n", __LINE__, #c); } while (0)

static void set(int to) { on = to, version++; }

static int pad_is(int lx, int want_lx, int rx, int want_rx) {
    int32_t l[2] = {lx, -900}, r[2] = {rx, 400};
    mirror_world_pad(l, r);
    return l[0] == want_lx && r[0] == want_rx && l[1] == -900 && r[1] == 400;   // up and down stay
}

// child = parent x (place, turn in radians, size), as the game computes a pane
static void below(const float p[12], float x, float y, float turn, float size, float out[12]) {
    const float c = cosf(turn) * size, s = sinf(turn) * size, l[12] = {c, -s, 0, x, s, c, 0, y, 0, 0, 1, 0};
    for (int r = 0; r < 3; r++)
        for (int k = 0; k < 4; k++)
            out[4 * r + k] = p[4 * r] * l[k] + p[4 * r + 1] * l[4 + k] + p[4 * r + 2] * l[8 + k] + (k == 3) * p[4 * r + 3];
}

static int near_to(const float a[12], const float b[12]) {
    for (int i = 0; i < 12; i++)
        if (fabsf(a[i] - b[i]) > 2e-3f) return 0;
    return 1;
}

// The minimap's shape: a disc off the middle, land turned and scaled below it, an icon far out on the land, and a part of
// the icon that is not mirrored itself. Where the disc is stays; all below it is the mirror image around its middle.
static void hud(void) {
    const float one[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    float disc[12], a[12], b[12], c[12], part[12], ma[12], mb[12], mc[12], mpart[12];
    below(one, 765, -360, 0, .9f, disc);
    below(disc, 0, 0, 1.9f, .5f, a), below(a, 300, -120, 0, 1, b), below(b, 40, 70, -1.2f, 2, c), below(c, 30, 5, 0, 1, part);
    below(disc, 0, 0, 1.9f, .5f, ma); CHECK(mirror_hud_reflect(disc, ma));
    below(ma, 300, -120, 0, 1, mb); CHECK(mirror_hud_reflect(ma, mb));
    below(mb, 40, 70, -1.2f, 2, mc); CHECK(mirror_hud_reflect(mb, mc));
    float want[12];
    memcpy(want, c, sizeof want);   // F C F around the disc's middle
    want[3] = 2 * 765 - c[3], want[1] = -c[1], want[4] = -c[4];
    CHECK(near_to(mc, want));
    CHECK(mc[0] * mc[5] - mc[1] * mc[4] > 0);   // readable, not a mirror image itself
    below(mc, 30, 5, 0, 1, mpart), below(want, 30, 5, 0, 1, part);
    CHECK(near_to(mpart, part));
    memcpy(want, mc, sizeof want);
    CHECK(mirror_hud_reflect(mb, mc) && !near_to(mc, want) && mirror_hud_reflect(mb, mc) && near_to(mc, want));   // twice: as before
    const float gone[12] = {0};
    memcpy(want, mc, sizeof want);
    CHECK(!mirror_hud_reflect(gone, mc) && !memcmp(mc, want, sizeof mc));
    memcpy(want, c, sizeof want), mirror_hud_flip(want);
    CHECK(want[0] == -c[0] && want[4] == -c[4] && want[3] == c[3] && want[1] == c[1]);
    float l[2] = {30, 5}, r[2] = {34, 7};
    mirror_hud_line(l, r);
    CHECK(l[0] == -34 && l[1] == 7 && r[0] == -30 && r[1] == 5);
}

int main(void) {
    hud();
    const MotionState held = {.acc = {.5f, .25f, -.8f}, .gyro = {.1f, .2f, .3f}, .angle = {1, 2, 3}, .dir = {1, 2, 3, 4, 5, 6, 7, 8, 9}};
    MotionState m = held;
    CHECK(pad_is(1234, 1234, -32768, -32768));
    mirror_world_motion(&m, 1);
    CHECK(!memcmp(&m, &held, sizeof m));

    set(1);
    CHECK(mirror_world_on() && mirror_world_steers());
    CHECK(pad_is(1234, -1234, -32768, 32767) && pad_is(32767, -32767, 0, 0));
    mirror_world_motion(&m, 1);
    CHECK(m.acc[0] == -.5f && m.acc[1] == .25f && m.acc[2] == -.8f);
    CHECK(m.gyro[0] == .1f && m.gyro[1] == -.2f && m.gyro[2] == -.3f);
    CHECK(m.angle[0] == 1 && m.angle[1] == -2 && m.angle[2] == -3);
    const float f[9] = {1, -2, -3, -4, 5, 6, -7, 8, 9};   // F R F
    CHECK(!memcmp(m.dir, f, sizeof f));
    mirror_world_motion(&m, 1);
    CHECK(!memcmp(&m, &held, sizeof m));   // the mirror of the mirror

    over = 1;   // a menu over the world: the picture stays mirrored, the menu is steered as it is drawn
    CHECK(mirror_world_on() && !mirror_world_steers() && pad_is(1234, 1234, 5, 5));
    over = 0;
    set(0);
    CHECK(!mirror_world_on() && pad_is(1234, 1234, 5, 5));
    puts(fails ? "mirror world: FAILED" : "mirror world: ok");
    return fails != 0;
}
