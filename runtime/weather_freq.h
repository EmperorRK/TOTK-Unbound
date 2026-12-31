// How often it rains and storms, and how hard (TOTK_WEATHER_RAIN_FREQ, TOTK_WEATHER_THUNDER_FREQ,
// TOTK_WEATHER_RAIN_INTENSITY). The game keeps its forecast, transitions and scripted weather. See weather_freq.c.
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct Cpu;

enum { WX_FREQ_NORMAL, WX_FREQ_LESS, WX_FREQ_MORE, WX_FREQ_NEVER, WX_FREQ_ALWAYS };
enum { WX_RAIN_NORMAL, WX_RAIN_LIGHT, WX_RAIN_HEAVY };

// A climate's chances, in the order the game's roll goes through them
enum { WX_CLEAR, WX_CLOUDY, WX_RAIN, WX_HEAVY_RAIN, WX_SUPER_HEAVY_RAIN, WX_THUNDER_DRY, WX_THUNDER_RAIN, WX_CHANCES };

typedef struct { int rain, thunder, strength; } WxFreq;

// The chances under these settings. Their sum stays the same; weather the climate never has stays impossible, except
// that light and heavy rain stand in for each other.
void weather_freq_chances(const float in[WX_CHANCES], const WxFreq *f, float out[WX_CHANCES]);

// Game thread, once per pad read while Link is in the world (world_env.c). following: another player's session sends
// the forecast, which is then left alone.
void weather_freq_guest(struct Cpu *c, uint64_t world, int following);

#ifdef __cplusplus
}
#endif
