// Dynamic weather frequency and rain intensity controls (TOTK_WEATHER_RAIN_FREQ, TOTK_WEATHER_THUNDER_FREQ,
// TOTK_WEATHER_RAIN_INTENSITY): adjusts the 3-day climate forecast tables in place so the game keeps natural weather
// transitions, HUD forecast icons, and scripted weather priority instead of locking one fixed weather.
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    WX_FREQ_NORMAL = 0,
    WX_FREQ_LESS,
    WX_FREQ_MORE,
    WX_FREQ_NEVER,
    WX_FREQ_ALWAYS,
};

enum {
    WX_INTENSITY_NORMAL = 0,
    WX_INTENSITY_LIGHT,
    WX_INTENSITY_HEAVY,
};

// Pure transform of a single 4-hour forecast block (exposed for unit tests).
// climate_has_rain / climate_has_thunder indicate whether this climate naturally experiences rain or storms.
int weather_freq_transform_block(int raw_weather, float roll, int climate_has_rain, int climate_has_thunder,
                                 int rain_freq, int thunder_freq, int rain_intensity);

// Called from world_env_guest() on the game thread once per pad read while Link is in the world.
// skipped when forced_weather != 0 (a fixed World weather cheat is active) or following_coop != 0.
void weather_freq_guest(uint64_t world_mgr, int forced_weather, int following_coop);

#ifdef __cplusplus
}
#endif
