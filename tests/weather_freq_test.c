// Unit tests for Dynamic Weather Frequency Controls (runtime/weather_freq.c).
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "weather_freq.h"
#include "world_state.h"

// Minimal runtime stubs for standalone unit testing.
unsigned cfg_version(void) { return 1; }
const char *cfg_value(const char *k) { (void)k; return "normal"; }
int mem_guest_readable(uint64_t a, size_t n) { (void)a; (void)n; return 0; }
void mem_thaw(uint64_t a, size_t n) { (void)a; (void)n; }
void rt_log(const char *fmt, ...) { (void)fmt; }

int main(void) {
    // 1. Normal leaves every weather untouched.
    for (int w = WS_CLEAR; w <= WS_SUPER_HEAVY_SNOW; w++) {
        assert(weather_freq_transform_block(w, 0.2f, 1, 1, WX_FREQ_NORMAL, WX_FREQ_NORMAL, WX_INTENSITY_NORMAL) == w);
    }

    // 2. Rain Never removes rain & sunshower, preserves snow.
    assert(weather_freq_transform_block(WS_RAIN, 0.2f, 1, 1, WX_FREQ_NEVER, WX_FREQ_NORMAL, WX_INTENSITY_NORMAL) == WS_CLEAR);
    assert(weather_freq_transform_block(WS_HEAVY_RAIN, 0.8f, 1, 1, WX_FREQ_NEVER, WX_FREQ_NORMAL, WX_INTENSITY_NORMAL) == WS_CLOUDY);
    assert(weather_freq_transform_block(WS_SNOW, 0.2f, 0, 0, WX_FREQ_NEVER, WX_FREQ_NORMAL, WX_INTENSITY_NORMAL) == WS_SNOW);

    // 3. Thunder Never downgrades thunder to rain (or cloudy if rain is also Never).
    assert(weather_freq_transform_block(WS_THUNDERSTORM, 0.1f, 1, 1, WX_FREQ_NORMAL, WX_FREQ_NEVER, WX_INTENSITY_NORMAL) == WS_RAIN);
    assert(weather_freq_transform_block(WS_THUNDERSTORM, 0.1f, 1, 1, WX_FREQ_NEVER, WX_FREQ_NEVER, WX_INTENSITY_NORMAL) == WS_CLOUDY);

    // 4. Rain Always in rain-eligible climate produces rain; in dry desert (has_rain=0) keeps clear.
    assert(weather_freq_transform_block(WS_CLEAR, 0.5f, 1, 1, WX_FREQ_ALWAYS, WX_FREQ_NORMAL, WX_INTENSITY_NORMAL) == WS_RAIN);
    assert(weather_freq_transform_block(WS_CLEAR, 0.5f, 0, 0, WX_FREQ_ALWAYS, WX_FREQ_NORMAL, WX_INTENSITY_NORMAL) == WS_CLEAR);

    // 5. Thunder Always + Light intensity -> ThunderRain; Heavy intensity -> Thunderstorm.
    assert(weather_freq_transform_block(WS_CLEAR, 0.5f, 1, 1, WX_FREQ_NORMAL, WX_FREQ_ALWAYS, WX_INTENSITY_LIGHT) == WS_THUNDER_RAIN);
    assert(weather_freq_transform_block(WS_CLEAR, 0.5f, 1, 1, WX_FREQ_NORMAL, WX_FREQ_ALWAYS, WX_INTENSITY_HEAVY) == WS_THUNDERSTORM);

    // 6. Rain Intensity Light/Heavy shifts Rain <-> HeavyRain.
    assert(weather_freq_transform_block(WS_HEAVY_RAIN, 0.5f, 1, 1, WX_FREQ_NORMAL, WX_FREQ_NORMAL, WX_INTENSITY_LIGHT) == WS_RAIN);
    assert(weather_freq_transform_block(WS_RAIN, 0.5f, 1, 1, WX_FREQ_NORMAL, WX_FREQ_NORMAL, WX_INTENSITY_HEAVY) == WS_HEAVY_RAIN);

    puts("weather_freq_test: all checks passed");
    return 0;
}
