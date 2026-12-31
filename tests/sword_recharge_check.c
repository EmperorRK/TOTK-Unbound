// The Master Sword's recharge hook (runtime/sword_recharge.c host_sword_recharge) without the game: the registered handler
// runs on a Cpu set up as the game's `fsub s0, s0, s8` finds it (s0 the frames left, s8 the frame's length).
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define RT_PATCH_PAGE 0x700472b000ull
#include "sword_recharge.c"

static const char *seconds = "600";
static unsigned version = 1;
const char *cfg_value(const char *name) { assert(!strcmp(name, "TOTK_SWORD_RECHARGE")); return seconds; }
unsigned cfg_version(void) { return version; }
void rt_log(const char *fmt, ...) { (void)fmt; }
static GuestFn hook;
static uint64_t hook_at;
void rt_register_host(uint64_t addr, GuestFn fn) { hook_at = addr, hook = fn; }

static void set(const char *s) { seconds = s, version++; }

// The frames left after one update of `step` frames
static float tick(float left, float step) {
    static Cpu c, before;
    memset(&c, 0x5a, sizeof c);
    memcpy(&c.v[0], &left, 4), memcpy(&c.v[8], &step, 4);
    before = c;
    hook(&c);
    assert(c.v[0] >> 32 == 0);   // a scalar write clears the rest
    memcpy(&left, &c.v[0], 4);
    before.v[0] = c.v[0];
    assert(!memcmp(&c, &before, sizeof c));   // nothing else changes
    return left;
}

static int updates(float left, float step) {
    int n = 0;
    while (left > 0) left = tick(left, step), n++;
    return n;
}

int main(void) {
    assert(hook && hook_at == RT_PATCH_PAGE + 0xde0);
    assert(tick(18000, 1) == 17999);              // the game's ten minutes stay
    assert(updates(18000, 1) == 18000);
    set("60"), assert(updates(18000, 1) == 1800);   // a minute, at 30 and at 60 fps
    assert(updates(18000, 0.5f) == 3600);
    assert(tick(900, 1) == 899);                  // a wait below the setting goes on as it is
    set("37"), assert(updates(18000, 1) == 37 * 30);
    set("20"), assert(tick(1200, 1) == 599);      // lowered while the sword recharges
    set("300"), assert(tick(599, 1) == 598);      // raised: the running wait keeps its length
    set("1"), assert(updates(18000, 1) == 150);   // below the slider: 5 s
    set("9999"), assert(tick(18000, 1) == 17999);
    set("0"), assert(tick(18000, 1) == 17999);
    set("-3"), assert(tick(18000, 1) == 17999);
    set("nan"), assert(tick(18000, 1) == 17999);
    set("abc"), assert(tick(18000, 1) == 17999);
    set(""), assert(tick(18000, 1) == 17999);
    printf("sword_recharge_check: ok\n");
    return 0;
}
