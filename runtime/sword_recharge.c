// Master Sword recharge time (TOTK_SWORD_RECHARGE, the Gear slider "Master Sword recharge"): the seconds the sword needs
// to get its energy back once it has run out, 5 to 600. 600 is the game's ten minutes.
//
// When the sword runs out, the game puts the frames of the wait (its parameter MasterSwordSleepFrames, 18000 at 30 a
// second) into a float of the save. The timer manager's update (1.2.1 main+0x198be1c, 1.4.3 main+0x5b8e68) takes the
// frame's length from it, `fsub s0, s0, s8`, and gives the sword its energy back at zero. The set `sword_recharge` turns
// that subtraction into a call here (page+0xde0), which first lowers a wait longer than the setting to the setting. So
// the setting holds for a wait that already runs, one loaded from a save included, and a mod's shorter wait stays.
// Raising the setting while the sword recharges adds nothing to that wait.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "host.h"

#if __has_include("patches.h")
#include "patches.h"
#endif

#ifdef RT_PATCH_PAGE

#define HOST_SWORD_RECHARGE (RT_PATCH_PAGE + 0xde0)

// The longest wait in the game's frames, 30 a second whatever the display's rate. Anything unreadable is the game's wait.
// Read again whenever the settings changed; only the timer manager's update calls it, so one thread at a time.
static float longest_wait(void) {
    static unsigned seen = ~0u;
    static float frames;
    unsigned v = cfg_version();
    if (v != seen) {
        double s = strtod(cfg_value("TOTK_SWORD_RECHARGE"), NULL);
        if (!(s > 0 && s < 600)) s = 600;
        if (s < 5) s = 5;
        frames = (float)(s * 30), seen = v;
    }
    return frames;
}

static void host_sword_recharge(Cpu *c) {
    float left, step, longest = longest_wait();
    memcpy(&left, &c->v[0], sizeof left);
    memcpy(&step, &c->v[8], sizeof step);
    if (left > longest) {
        rt_log("sword recharge: %.0f s left, now %.0f s", left / 30, longest / 30);
        left = longest;
    }
    left -= step;
    if (left <= 0) rt_log("sword recharge: done");   // once a wait: at zero the game no longer comes here
    uint32_t bits;
    memcpy(&bits, &left, sizeof bits);
    c->v[0] = bits;   // a scalar result clears the rest of the register
}

__attribute__((constructor)) static void sword_recharge_register(void) {
    rt_register_host(HOST_SWORD_RECHARGE, host_sword_recharge);
}

#endif
