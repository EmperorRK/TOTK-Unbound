// Dynamic weather frequency and rain intensity controls (weather_freq.h).
//
// Operates on the weather manager's 52-climate forecast table (world + 0xd0 -> +0x220, verified on 1.2.1 and 1.4.3;
// same layout as coop_weather.c): 52 Climate structs of 0x178 bytes, each holding 3 days of 6 four-hour weather blocks
// and 24 deterministic random floats.
#include "weather_freq.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#include "cfg.h"
#include "host.h"
#include "world_state.h"

enum { WF_CLIMATES = 52, WF_DAYS = 3, WF_BLOCKS = 6, WF_WEATHERS = 16, WF_TICK_READS = 30 };

typedef struct {
    int32_t weather[WF_BLOCKS];
    float roll[24];
} WfDay;

typedef struct {
    uint64_t params;
    int32_t number;
    WfDay day[WF_DAYS];
    int32_t rest;
} WfClimate;

_Static_assert(sizeof(WfClimate) == 0x178 && offsetof(WfClimate, day) == 0x0c, "game climate layout");

typedef struct {
    WfDay day[WF_DAYS];
} WfForecast;

static int is_rain_only(int w) { return w == WS_RAIN || w == WS_HEAVY_RAIN || w == WS_SUNSHOWER; }
static int is_thunder(int w) { return w == WS_THUNDERSTORM || w == WS_THUNDER_RAIN; }
static int is_dry_clear_or_cloudy(int w) { return w == WS_CLEAR || w == WS_CLOUDY; }

static float clamp01(float r) {
    if (!isfinite(r)) return 0.5f;
    r = r - floorf(r);
    return r < 0.0f ? r + 1.0f : r;
}

int weather_freq_transform_block(int raw_weather, float roll, int climate_has_rain, int climate_has_thunder,
                                 int rain_freq, int thunder_freq, int rain_intensity) {
    int w = raw_weather;
    float r = clamp01(roll);

    // 1. Thunderstorm frequency (evaluated independently from plain rain).
    if (thunder_freq == WX_FREQ_NEVER) {
        if (is_thunder(w)) {
            w = (rain_freq == WX_FREQ_NEVER) ? WS_CLOUDY : WS_RAIN;
        }
    } else if (thunder_freq == WX_FREQ_LESS) {
        if (is_thunder(w) && r < 0.65f) {
            w = (rain_freq == WX_FREQ_NEVER) ? WS_CLOUDY : WS_RAIN;
        }
    } else if (thunder_freq == WX_FREQ_MORE) {
        if (climate_has_thunder && !is_thunder(w) && (is_rain_only(w) || is_dry_clear_or_cloudy(w))) {
            float thresh = is_rain_only(w) ? 0.55f : 0.30f;
            if (r < thresh) w = WS_THUNDERSTORM;
        }
    } else if (thunder_freq == WX_FREQ_ALWAYS) {
        if (climate_has_thunder && (is_rain_only(w) || is_dry_clear_or_cloudy(w) || is_thunder(w))) {
            w = (rain_intensity == WX_INTENSITY_LIGHT) ? WS_THUNDER_RAIN : WS_THUNDERSTORM;
        }
    }

    // 2. Rain frequency (does not override thunderstorm blocks unless thunder_freq is not Always).
    if (rain_freq == WX_FREQ_NEVER) {
        if (is_rain_only(w)) {
            w = (r < 0.5f) ? WS_CLEAR : WS_CLOUDY;
        }
    } else if (rain_freq == WX_FREQ_LESS) {
        if (is_rain_only(w) && r < 0.65f) {
            w = (r < 0.32f) ? WS_CLEAR : WS_CLOUDY;
        }
    } else if (rain_freq == WX_FREQ_MORE) {
        if (climate_has_rain && is_dry_clear_or_cloudy(w)) {
            float thresh = (w == WS_CLOUDY) ? 0.60f : 0.35f;
            if (r < thresh) w = WS_RAIN;
        }
    } else if (rain_freq == WX_FREQ_ALWAYS) {
        if (climate_has_rain && !is_thunder(w) && (is_dry_clear_or_cloudy(w) || is_rain_only(w))) {
            w = (rain_intensity == WX_INTENSITY_HEAVY) ? WS_HEAVY_RAIN : WS_RAIN;
        }
    }

    // 3. Rain intensity: shifts light <-> heavy rain and thunder-rain <-> full thunderstorm.
    if (rain_intensity == WX_INTENSITY_LIGHT) {
        if (w == WS_HEAVY_RAIN) w = WS_RAIN;
        else if (w == WS_THUNDERSTORM) w = WS_THUNDER_RAIN;
    } else if (rain_intensity == WX_INTENSITY_HEAVY) {
        if (w == WS_RAIN || w == WS_SUNSHOWER) w = WS_HEAVY_RAIN;
        else if (w == WS_THUNDER_RAIN) w = WS_THUNDERSTORM;
    }

    return w;
}

static int parse_freq(const char *key) {
    const char *v = cfg_value(key);
    if (!v || !*v || !strcmp(v, "normal")) return WX_FREQ_NORMAL;
    if (!strcmp(v, "less")) return WX_FREQ_LESS;
    if (!strcmp(v, "more")) return WX_FREQ_MORE;
    if (!strcmp(v, "never")) return WX_FREQ_NEVER;
    if (!strcmp(v, "always")) return WX_FREQ_ALWAYS;
    return WX_FREQ_NORMAL;
}

static int parse_intensity(void) {
    const char *v = cfg_value("TOTK_WEATHER_RAIN_INTENSITY");
    if (!v || !*v || !strcmp(v, "normal")) return WX_INTENSITY_NORMAL;
    if (!strcmp(v, "light")) return WX_INTENSITY_LIGHT;
    if (!strcmp(v, "heavy")) return WX_INTENSITY_HEAVY;
    return WX_INTENSITY_NORMAL;
}

// Climates that never naturally get rain (snowfields, deserts, volcanic, Depths) unless their own forecast has it.
static int climate_allows_rain_by_id(int id) {
    switch (id) {
    case 2: case 3: case 4: case 5: case 6: case 14: case 17: case 21: case 22: case 45:
        return 0;
    default:
        return 1;
    }
}

static int valid_ptr(uint64_t p, size_t n) {
    return p >= 0x1000000 && p < 0x8000000000ull && !(p & 3) && mem_guest_readable(p, n);
}

static int forecast_valid(const WfDay *day) {
    for (int d = 0; d < WF_DAYS; d++)
        for (int b = 0; b < WF_BLOCKS; b++)
            if ((uint32_t)day[d].weather[b] >= WF_WEATHERS) return 0;
    return 1;
}

static struct {
    unsigned ticks;
    unsigned cfg_ver;
    uint64_t table_addr;
    uint8_t has_raw[WF_CLIMATES];
    WfForecast raw[WF_CLIMATES];
    WfForecast applied[WF_CLIMATES];
    int active;
} wf = {.cfg_ver = ~0u};

void weather_freq_guest(uint64_t world_mgr, int forced_weather, int following_coop) {
    int rain_freq = parse_freq("TOTK_WEATHER_RAIN_FREQ");
    int thunder_freq = parse_freq("TOTK_WEATHER_THUNDER_FREQ");
    int rain_int = parse_intensity();
    int want = (!forced_weather && !following_coop) &&
               (rain_freq != WX_FREQ_NORMAL || thunder_freq != WX_FREQ_NORMAL || rain_int != WX_INTENSITY_NORMAL);
    unsigned ver = cfg_version();
    int settings_changed = (ver != wf.cfg_ver);

    if (!want && !wf.active) {
        wf.cfg_ver = ver;
        return;
    }
    if (!settings_changed && (wf.ticks++ % WF_TICK_READS != 0)) return;
    wf.cfg_ver = ver;

    if (!valid_ptr(world_mgr, 0xd8)) return;
    uint64_t wm = 0;
    memcpy(&wm, (const void *)(uintptr_t)(world_mgr + 0xd0), 8);
    if (!valid_ptr(wm, 0x228)) return;
    uint64_t climates_addr = 0;
    memcpy(&climates_addr, (const void *)(uintptr_t)(wm + 0x220), 8);
    if (!valid_ptr(climates_addr, WF_CLIMATES * sizeof(WfClimate))) return;

    if (climates_addr != wf.table_addr) {
        wf.table_addr = climates_addr;
        memset(wf.has_raw, 0, sizeof wf.has_raw);
    }

    int changed_climates = 0;
    for (int i = 0; i < WF_CLIMATES; i++) {
        uint64_t caddr = climates_addr + (uint64_t)i * sizeof(WfClimate);
        WfClimate c;
        memcpy(&c, (const void *)(uintptr_t)caddr, sizeof c);
        if (c.number != i || !forecast_valid(c.day)) continue;

        // Capture fresh forecasts rolled by the game.
        if (!wf.has_raw[i] || (wf.active && memcmp(c.day, wf.applied[i].day, sizeof c.day) != 0) || !wf.active) {
            memcpy(wf.raw[i].day, c.day, sizeof c.day);
            wf.has_raw[i] = 1;
        }

        WfForecast target;
        if (!want) {
            target = wf.raw[i];
        } else {
            int has_rain = climate_allows_rain_by_id(i);
            int has_thunder = has_rain;
            for (int d = 0; d < WF_DAYS; d++) {
                for (int b = 0; b < WF_BLOCKS; b++) {
                    int w0 = wf.raw[i].day[d].weather[b];
                    if (is_rain_only(w0)) has_rain = 1;
                    if (is_thunder(w0)) has_rain = has_thunder = 1;
                }
            }
            target = wf.raw[i];
            for (int d = 0; d < WF_DAYS; d++) {
                for (int b = 0; b < WF_BLOCKS; b++) {
                    target.day[d].weather[b] = weather_freq_transform_block(
                        wf.raw[i].day[d].weather[b], wf.raw[i].day[d].roll[b],
                        has_rain, has_thunder, rain_freq, thunder_freq, rain_int);
                }
            }
        }

        if (memcmp(c.day, target.day, sizeof c.day) != 0) {
            uint64_t dst = caddr + offsetof(WfClimate, day);
            mem_thaw(dst, sizeof target.day);
            memcpy((void *)(uintptr_t)dst, target.day, sizeof target.day);
            changed_climates++;
        }
        wf.applied[i] = target;
    }

    wf.active = want;
    if (changed_climates && settings_changed) {
        rt_log("weather freq: updated %d climates (rain=%d, thunder=%d, intensity=%d)",
               changed_climates, rain_freq, thunder_freq, rain_int);
    }
}
