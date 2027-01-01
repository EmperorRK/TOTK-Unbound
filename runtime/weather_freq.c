// How often it rains and storms (weather_freq.h).
//
// The game has 52 climates. Each keeps a forecast of three days with six 4-hour blocks (coop_weather.c has the layout).
// A block is one weighted roll over the climate's chances (1.2.1 main+0xD69970, inside the day's roll main+0xD696FC;
// 1.4.3 main+0x8C074C). At the end of a day the days move up by one and a new third day is rolled. The save keeps the
// weather of all three days, but not their 24 random numbers, which are rolled again at every load.
//
// The chances come from the game's getter (1.2.1 main+0xD69D00, 1.4.3 main+0x8C136C: climate, chance id 9..15, answer in
// s0). The settings change those chances, and blocks are rolled again here with the result:
//   - every block, when a setting changes while playing, so that the change shows at once;
//   - the days the game has just rolled, when a day ends;
//   - after a load only the blocks that the settings rule out (rain in a save made before Never was picked). Rolling
//     more would thin out "less" and thicken "more" with every load, as the saved forecast already has them in it.
// A weather that an event writes into the forecast changes no random numbers, which tells it from a load; it is kept.
//
// ThunderStorm is thunder without rain, ThunderRain a storm with rain (the game's "may it rain" at 1.2.1 main+0x1B4D518
// counts only the second). The sunshower is no part of the forecast: a lottery every hour sets a byte behind the
// climates, which turns a clear block into it. Never holds that byte at 0.
#include "weather_freq.h"

#include <stddef.h>
#include <string.h>

#include "cfg.h"
#include "cpu.h"
#include "host.h"
#include "layout.h"
#include "platform/platform.h"

enum { CLIMATES = 52, DAYS = 3, BLOCKS = 6, LOOK_READS = 30 };   // a look at the forecast about twice a second
#define SUN_SHOWER 0x4c6c
typedef struct { int32_t weather[BLOCKS]; float roll[24]; } Day;
typedef struct { uint64_t params; int32_t number; Day day[DAYS]; int32_t rest; } Climate;
_Static_assert(sizeof(Climate) == 0x178 && offsetof(Climate, day) == 0xc, "the game's climate");

static const struct { int32_t weather; int id; } CHANCE[WX_CHANCES] = {   // the game's weather type and the getter's id
    {0, 9}, {1, 10}, {2, 13}, {3, 11}, {10, 12}, {6, 14}, {7, 15},
};

static float times(int freq) { return freq == WX_FREQ_NEVER ? 0.f : freq == WX_FREQ_LESS ? 1.f / 3 : freq == WX_FREQ_MORE ? 3.f : 1.f; }

void weather_freq_chances(const float in[WX_CHANCES], const WxFreq *f, float out[WX_CHANCES]) {
    const float dry = in[WX_CLEAR] + in[WX_CLOUDY], wet = in[WX_RAIN] + in[WX_HEAVY_RAIN] + in[WX_SUPER_HEAVY_RAIN],
                storm = in[WX_THUNDER_DRY] + in[WX_THUNDER_RAIN], total = dry + wet + storm;
    memcpy(out, in, WX_CHANCES * sizeof *out);
    if (!(total > 0) || (!f->rain && !f->thunder && !f->strength)) return;
    float w = wet * times(f->rain), s = storm * times(f->thunder);
    // More leaves a tenth of the time dry, unless the climate itself has less
    const float most = wet + storm > .9f * total ? wet + storm : .9f * total;
    if (w + s > most) {
        const float fit = most / (w + s);
        w *= fit, s *= fit;
    }
    if (f->thunder == WX_FREQ_ALWAYS && storm > 0) s = total, w = 0;
    else if (f->rain == WX_FREQ_ALWAYS && wet > 0) w = total - s;
    const float d = total - w - s > 1e-4f * total ? total - w - s : 0;
    if (dry > 0) out[WX_CLEAR] *= d / dry, out[WX_CLOUDY] *= d / dry;
    else out[WX_CLOUDY] = d;
    for (int i = WX_RAIN; i <= WX_SUPER_HEAVY_RAIN; i++) out[i] = wet > 0 ? in[i] * (w / wet) : 0;
    for (int i = WX_THUNDER_DRY; i <= WX_THUNDER_RAIN; i++) out[i] = storm > 0 ? in[i] * (s / storm) : 0;
    if (f->strength == WX_RAIN_LIGHT) {
        out[WX_RAIN] += out[WX_HEAVY_RAIN] + out[WX_SUPER_HEAVY_RAIN];
        out[WX_HEAVY_RAIN] = out[WX_SUPER_HEAVY_RAIN] = 0;
    } else if (f->strength == WX_RAIN_HEAVY) {
        out[WX_HEAVY_RAIN] += out[WX_RAIN];
        out[WX_RAIN] = 0;
    }
}

static struct {
    unsigned version, reads;
    WxFreq now, applied;       // the settings; the ones the forecast was last rolled for
    int started;               // applied is set
    uint64_t table;            // the climates whose chances are read
    float chance[CLIMATES][WX_CHANCES];
    uint8_t known[CLIMATES];   // last holds this climate's days as they were left
    Day last[CLIMATES][DAYS];
    uint64_t random;
} W = {.version = ~0u};

static int choice(const char *key, const char *const *names, int n) {
    const char *v = cfg_value(key);
    for (int i = 0; v && i < n; i++)
        if (!strcmp(v, names[i])) return i;
    return 0;
}

static void read_settings(void) {
    static const char *const freq[] = {"normal", "less", "more", "never", "always"}, *const strength[] = {"normal", "light", "heavy"};
    unsigned version = cfg_version();
    if (version == W.version) return;
    W.version = version;
    W.now = (WxFreq){choice("TOTK_WEATHER_RAIN_FREQ", freq, 5), choice("TOTK_WEATHER_THUNDER_FREQ", freq, 5),
                     choice("TOTK_WEATHER_RAIN_INTENSITY", strength, 3)};
}

static int is_on(const WxFreq *f) { return f->rain || f->thunder || f->strength; }

static uint64_t climates(uint64_t world) {   // 0: not there
    uint64_t weather = mem_guest_readable(world, 0xd8) ? LD64(world + 0xd0) : 0;
    uint64_t at = weather && mem_guest_readable(weather, 0x228) ? LD64(weather + 0x220) : 0;
    return at && mem_guest_readable(at, SUN_SHOWER + 1) ? at : 0;
}

static float random_share(void) {   // 0 to 1, without 1
    if (!W.random) W.random = plat_now_ns() | 1;
    W.random ^= W.random << 13, W.random ^= W.random >> 7, W.random ^= W.random << 17;
    return (float)(W.random >> 40) / 16777216.f;
}

static int32_t roll(const float chance[WX_CHANCES]) {
    float total = 0;
    int pick = 0;
    for (int i = 0; i < WX_CHANCES; i++) total += chance[i];
    float at = random_share() * total;
    for (int i = 0; i < WX_CHANCES; i++) {
        if (!(chance[i] > 0)) continue;
        pick = i;
        if ((at -= chance[i]) < 0) break;
    }
    return CHANCE[pick].weather;
}

// The weather is one this climate has, and the settings leave no chance for it
static int ruled_out(int32_t weather, const float game[WX_CHANCES], const float chance[WX_CHANCES]) {
    for (int i = 0; i < WX_CHANCES; i++)
        if (CHANCE[i].weather == weather) return game[i] > 0 && !(chance[i] > 0);
    return 0;
}

static int same_day(const Day *a, const Day *b) { return !memcmp(a, b, sizeof *a); }

void weather_freq_guest(Cpu *c, uint64_t world, int following) {
    const uint64_t getter = rt_game_version == 121 ? 0xD69D00 : rt_game_version == 143 ? 0x8C136C : 0;
    if (!getter) return;
    if (following) {
        memset(W.known, 0, sizeof W.known);
        return;
    }
    read_settings();
    if (!W.started) W.applied = W.now, W.started = 1;
    const int changed = memcmp(&W.now, &W.applied, sizeof W.now) != 0;
    if (!changed && !is_on(&W.now)) return;
    const int look = changed || W.reads++ % LOOK_READS == 0;
    if (!look && W.now.rain != WX_FREQ_NEVER) return;
    const uint64_t table = climates(world);
    if (!table) return;
    if (W.now.rain == WX_FREQ_NEVER && LD8(table + SUN_SHOWER)) {
        mem_thaw(table + SUN_SHOWER, 1);
        *(volatile uint8_t *)(uintptr_t)(table + SUN_SHOWER) = 0;
    }
    if (!look) return;
    if (table != W.table) {
        for (int i = 0; i < CLIMATES; i++)
            for (int k = 0; k < WX_CHANCES; k++) {
                rt_call(c, MOD_MAIN_BASE + getter, 2, table + (uint64_t)i * sizeof(Climate), (uint64_t)CHANCE[k].id);
                memcpy(&W.chance[i][k], &c->v[0], sizeof(float));
                if (!(W.chance[i][k] >= 0 && W.chance[i][k] < 1e6f)) W.chance[i][k] = 0;
            }
        W.table = table;
        memset(W.known, 0, sizeof W.known);
        int wet = 0, storms = 0;
        for (int i = 0; i < CLIMATES; i++) {
            const float *p = W.chance[i];
            wet += p[WX_RAIN] + p[WX_HEAVY_RAIN] + p[WX_SUPER_HEAVY_RAIN] > 0, storms += p[WX_THUNDER_DRY] + p[WX_THUNDER_RAIN] > 0;
        }
        rt_log("weather: %d of %d climates have rain, %d have thunderstorms", wet, CLIMATES, storms);
    }
    int rolled = 0, wet = 0, storms = 0;
    for (int i = 0; i < CLIMATES; i++) {
        const uint64_t at = table + (uint64_t)i * sizeof(Climate);
        Climate now;
        memcpy(&now, (const void *)(uintptr_t)at, sizeof now);
        if (now.number != i) continue;
        float chance[WX_CHANCES], before[WX_CHANCES];
        weather_freq_chances(W.chance[i], &W.now, chance);
        weather_freq_chances(W.chance[i], &W.applied, before);
        // Which blocks: from this day on all of them, and in every day the ones ruled out
        int from = DAYS, check = 0;
        const Day *last = W.last[i];
        if (changed) from = memcmp(chance, before, sizeof chance) ? 0 : DAYS;
        else if (!W.known[i]) check = 1;
        else if (!memcmp(now.day, last, sizeof now.day)) from = DAYS;
        else if (same_day(&now.day[0], &last[1]) && same_day(&now.day[1], &last[2])) from = 2;
        else if (same_day(&now.day[0], &last[2])) from = 1;
        else check = memcmp(now.day[0].roll, last[0].roll, sizeof now.day[0].roll) != 0;
        for (int d = 0; d < DAYS; d++)
            for (int b = 0; b < BLOCKS; b++) {
                const int32_t was = now.day[d].weather[b];
                if (d < from && !(check && ruled_out(was, W.chance[i], chance))) continue;
                now.day[d].weather[b] = roll(chance);
                rolled++;
            }
        if (from < DAYS || check) {
            mem_thaw(at + offsetof(Climate, day), sizeof now.day);
            for (int d = 0; d < DAYS; d++)   // only the weather: the random numbers are the game's
                memcpy((void *)(uintptr_t)(at + offsetof(Climate, day) + (uint64_t)d * sizeof(Day)), now.day[d].weather, sizeof now.day[d].weather);
        }
        for (int b = 0; b < DAYS * BLOCKS; b++) {
            const int32_t w = now.day[b / BLOCKS].weather[b % BLOCKS];
            wet += w == 2 || w == 3 || w == 10, storms += w == 6 || w == 7;
        }
        memcpy(W.last[i], now.day, sizeof now.day);
        W.known[i] = 1;
    }
    if (rolled) rt_log("weather: %d forecast blocks rolled (%s; rain %d, thunder %d, strength %d): %d with rain, %d with storms now", rolled,
                       changed ? "settings changed" : "new day or load", W.now.rain, W.now.thunder, W.now.strength, wet, storms);
    W.applied = W.now;
    if (!is_on(&W.now)) memset(W.known, 0, sizeof W.known);
}
