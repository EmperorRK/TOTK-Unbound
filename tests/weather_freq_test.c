// runtime/weather_freq.c without the game: the chances it makes, and its work on a forecast laid out as the game's.
// clang -std=gnu11 -Iruntime -I<folder with a layout.h: #define MOD_MAIN_BASE 0x7000000000ull> tests/weather_freq_test.c
//   runtime/weather_freq.c -o <out>, then run it
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "cpu.h"
#include "host.h"
#include "platform/platform.h"
#include "weather_freq.h"

#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

typedef struct { int32_t weather[6]; float roll[24]; } Day;
typedef struct { uint64_t params; int32_t number; Day day[3]; int32_t rest; } Climate;

// ---- the parts of the runtime it calls
const int rt_game_version = 121;
static const char *rain = "normal", *thunder = "normal", *strength = "normal";
static unsigned version = 1;
static int calls;
static struct { Climate climate[52]; uint8_t rest[0x100]; } table;
static uint8_t manager[0x100], weather[0x300];
#define SUN_SHOWER (((uint8_t *)&table)[0x4c6c])

unsigned cfg_version(void) { return version; }
const char *cfg_value(const char *k) { return strstr(k, "INTENSITY") ? strength : strstr(k, "THUNDER") ? thunder : rain; }
int mem_guest_readable(uint64_t a, uint64_t n) { (void)n; return a != 0; }
void mem_thaw(uint64_t a, uint64_t n) { (void)a, (void)n; }
void rt_log(const char *f, ...) { (void)f; }
uint64_t plat_now_ns(void) { return 12345; }

static const float FIELD[] = {.4f, .3f, .15f, .05f, 0, 0, .1f}, DESERT[] = {.9f, .1f, 0, 0, 0, 0, 0};   // even climates, odd ones
uint64_t rt_call(Cpu *c, uint64_t fn, int n, ...) {
    va_list v;
    va_start(v, n);
    uint64_t climate = va_arg(v, uint64_t);
    int id = (int)va_arg(v, uint64_t);
    va_end(v);
    CHECK(fn == 0x7000000000ull + 0xD69D00 && n == 2 && id >= 9 && id <= 15);
    static const int slot[] = {0, 1, 3, 4, 2, 5, 6};   // ids 9..15
    float f = (((Climate *)(uintptr_t)climate)->number & 1 ? DESERT : FIELD)[slot[id - 9]];
    memset(&c->v[0], 0, sizeof c->v[0]);
    memcpy(&c->v[0], &f, 4);
    calls++;
    return 0;
}

// ---- the game's side
static float share(void) { return (float)rand() / ((float)RAND_MAX + 1); }
static void game_day(int i, Day *d) {
    static const int type[] = {0, 1, 2, 3, 10, 6, 7};
    const float *p = i & 1 ? DESERT : FIELD;
    for (int b = 0; b < 6; b++) {
        float at = share();
        int k = 0;
        while (k < 6 && (at -= p[k]) >= 0) k++;
        d->weather[b] = type[k];
    }
    for (int r = 0; r < 24; r++) d->roll[r] = share();
}
static void new_rolls(void) {   // a load: the weather from the save, the random numbers new
    for (int i = 0; i < 52; i++) for (int d = 0; d < 3; d++) for (int r = 0; r < 24; r++) table.climate[i].day[d].roll[r] = share();
}
static void next_day(void) {
    for (int i = 0; i < 52; i++) {
        Day *d = table.climate[i].day;
        d[0] = d[1], d[1] = d[2];
        game_day(i, &d[2]);
    }
}
static int is_rain(int w) { return w == 2 || w == 3 || w == 10; }
static int blocks(int rest, int first, int (*is)(int)) {   // in climates i with i % 2 == rest, from day first on
    int n = 0;
    for (int i = rest; i < 52; i += 2) for (int d = first; d < 3; d++) for (int b = 0; b < 6; b++) n += is(table.climate[i].day[d].weather[b]);
    return n;
}
static int is_storm(int w) { return w == 6 || w == 7; }
static int is_light(int w) { return w == 2; }
static int is_heavy(int w) { return w == 3; }
static Cpu cpu;
static void look(int following) { for (int i = 0; i < 31; i++) weather_freq_guest(&cpu, (uint64_t)(uintptr_t)manager, following); }
static void set(const char *r, const char *t, const char *s) { rain = r, thunder = t, strength = s, version++; }

static float sum(const float *p) { float s = 0; for (int i = 0; i < WX_CHANCES; i++) s += p[i]; return s; }

static void chances(void) {
    float out[WX_CHANCES];
    for (int r = 0; r < 5; r++) for (int t = 0; t < 5; t++) for (int s = 0; s < 3; s++) {
        WxFreq f = {r, t, s};
        weather_freq_chances(FIELD, &f, out);
        CHECK(fabsf(sum(out) - 1) < 1e-5f);
        for (int i = 0; i < WX_CHANCES; i++) CHECK(out[i] >= 0);
        weather_freq_chances(DESERT, &f, out);
        for (int i = 0; i < WX_CHANCES; i++) CHECK(fabsf(out[i] - DESERT[i]) < 1e-6f);   // no rain where the game has none
    }
    weather_freq_chances(FIELD, &(WxFreq){0}, out);
    CHECK(!memcmp(out, FIELD, sizeof out));
    weather_freq_chances(FIELD, &(WxFreq){.rain = WX_FREQ_LESS}, out);
    CHECK(fabsf(out[WX_RAIN] - .05f) < 1e-5f && fabsf(out[WX_THUNDER_RAIN] - .1f) < 1e-5f && fabsf(out[WX_CLEAR] / out[WX_CLOUDY] - 4.f / 3) < 1e-4f);
    weather_freq_chances(FIELD, &(WxFreq){.rain = WX_FREQ_MORE}, out);
    CHECK(out[WX_RAIN] > .3f && out[WX_CLEAR] > 0);
    weather_freq_chances(FIELD, &(WxFreq){.rain = WX_FREQ_ALWAYS}, out);
    CHECK(out[WX_CLEAR] == 0 && out[WX_CLOUDY] == 0 && fabsf(out[WX_THUNDER_RAIN] - .1f) < 1e-5f);
    weather_freq_chances(FIELD, &(WxFreq){.rain = WX_FREQ_NEVER, .thunder = WX_FREQ_ALWAYS}, out);
    CHECK(fabsf(out[WX_THUNDER_RAIN] - 1) < 1e-5f && out[WX_CLEAR] == 0);
    weather_freq_chances(FIELD, &(WxFreq){.strength = WX_RAIN_HEAVY}, out);
    CHECK(out[WX_RAIN] == 0 && fabsf(out[WX_HEAVY_RAIN] - .2f) < 1e-5f);
}

int main(void) {
    chances();
    uint64_t p = (uint64_t)(uintptr_t)weather;
    memcpy(manager + 0xd0, &p, 8);
    p = (uint64_t)(uintptr_t)&table;
    memcpy(weather + 0x220, &p, 8);
    for (int i = 0; i < 52; i++) {
        table.climate[i].number = i;
        for (int d = 0; d < 3; d++) game_day(i, &table.climate[i].day[d]);
    }
    static __typeof__(table) before, rolled;

    // Normal: nothing is read or written
    before = table, SUN_SHOWER = 1, before = table;
    look(0);
    CHECK(!memcmp(&before, &table, sizeof table) && !calls);

    // Never, picked while playing: no rain in any day, storms stay possible, the random numbers and the desert are untouched
    set("never", "normal", "normal"), look(0);
    CHECK(blocks(0, 0, is_rain) == 0 && blocks(0, 0, is_storm) > 0 && SUN_SHOWER == 0);
    for (int i = 0; i < 52; i++) for (int d = 0; d < 3; d++) {
        CHECK(!memcmp(before.climate[i].day[d].roll, table.climate[i].day[d].roll, sizeof before.climate[i].day[d].roll));
        if (i & 1) CHECK(!memcmp(&before.climate[i].day[d], &table.climate[i].day[d], sizeof(Day)));
    }
    CHECK(calls == 52 * WX_CHANCES);

    // A new day: the first two stay, the third follows the settings
    before = table, next_day(), rolled = table, look(0);
    CHECK(blocks(0, 0, is_rain) == 0);
    for (int i = 0; i < 52; i++) CHECK(!memcmp(table.climate[i].day, &before.climate[i].day[1], 2 * sizeof(Day)));
    CHECK(memcmp(&rolled, &table, sizeof table));
    next_day(), next_day(), look(0);   // two at once
    CHECK(blocks(0, 1, is_rain) == 0);

    // An event's own rain changes no random numbers: it stays
    table.climate[0].day[0].weather[2] = 3, look(0);
    CHECK(table.climate[0].day[0].weather[2] == 3);

    // A load of a save with rain in it: only the rain goes
    for (int i = 0; i < 52; i++) for (int d = 0; d < 3; d++) game_day(i, &table.climate[i].day[d]);
    before = table, look(0);
    for (int i = 0; i < 52; i++) for (int d = 0; d < 3; d++) for (int b = 0; b < 6; b++) {
        int was = before.climate[i].day[d].weather[b], is = table.climate[i].day[d].weather[b];
        CHECK(is_rain(was) ? !is_rain(is) : is == was);
    }

    // Less: loads change nothing, so they cannot thin the rain out further
    set("less", "normal", "normal"), look(0);
    before = table;
    for (int n = 0; n < 50; n++) {
        new_rolls(), look(0);
        for (int i = 0; i < 52; i++) for (int d = 0; d < 3; d++)
            CHECK(!memcmp(before.climate[i].day[d].weather, table.climate[i].day[d].weather, 24));
    }

    // How often it rains over many days: about 6.7 % of the blocks with less, 20 % with normal
    int less = 0;
    for (int n = 0; n < 300; n++) next_day(), look(0), less += blocks(0, 2, is_rain);
    CHECK(fabsf(less / (300.f * 26 * 6) - .2f / 3) < .01f);

    // Always and heavy, then another player's session, which is left alone
    set("always", "never", "heavy"), look(0);
    CHECK(blocks(0, 0, is_heavy) == 26 * 18 && blocks(1, 0, is_rain) == 0);
    next_day(), before = table, look(1);
    CHECK(!memcmp(&before, &table, sizeof table));
    look(0);
    CHECK(blocks(0, 0, is_heavy) == 26 * 18);
    set("always", "never", "light"), look(0);
    CHECK(blocks(0, 0, is_light) == 26 * 18);

    // Back to normal: the game's own chances again, and then no more work
    set("normal", "normal", "normal"), look(0);
    int wet = blocks(0, 0, is_rain);
    CHECK(wet > 40 && wet < 160 && blocks(0, 0, is_storm) > 10);
    next_day(), before = table, look(0);
    CHECK(!memcmp(&before, &table, sizeof table));
    puts("weather_freq_test: all checks passed");
    return 0;
}
