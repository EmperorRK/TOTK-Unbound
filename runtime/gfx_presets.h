// One-click graphics quality presets ("Potato" through "Savage" + PC Handheld) and "Use less RAM" mode.
// Keeps cfg_device.c focused on hardware detection and "Recommended for this PC".
#pragma once
#include <stddef.h>

// Apply a named graphics preset ("potato", "low", "original", "high", "savage", "handheld").
// Writes the preset's settings via cfg_set and saves totk.ini. Returns 1 on success, 0 on unknown name or save failure.
int gfx_preset_apply(const char *name);

// Preview what settings would change if `name` were applied: "key = value (now)\n..."
int gfx_preset_preview(const char *name, char *out, size_t cap);

// Detect which preset currently matches all stored settings, or "custom" if none match.
const char *gfx_preset_current(void);

// 1 when "Use less RAM" mode (TOTK_LOW_RAM=1) is enabled.
int gfx_low_ram_enabled(void);
