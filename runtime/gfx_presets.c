// One-click graphics quality presets ("Potato" through "Savage" + PC Handheld) and "Use less RAM" mode.
#include "gfx_presets.h"

#include <stdio.h>
#include <string.h>

#include "cfg.h"
#include "host.h"

typedef struct {
    const char *key, *value;
} PresetPair;

typedef struct {
    const char *name;
    const PresetPair *pairs;
    size_t count;
} GfxPreset;

static const PresetPair kPotato[] = {
    {"OUTPUT_RES", "1280x720"},
    {"RENDER_SCALE", "75"},
    {"DYNAMIC_RES", "1"},
    {"SCENE_UPSCALER", "fsr3"},
    {"DLSS", "performance"},
    {"FPS_LIMIT", "30"},
    {"ANISO", "game"},
    {"SHADOW_RES", "256"},
    {"SHADOW_SCALE", "1"},
    {"SHADOW_RANGE", "75"},
    {"GRASS_RANGE", "75"},
    {"DRAW_DISTANCE", "off"},
    {"DISTANCE_FADE", "0"},
    {"GTAO_QUALITY", "off"},
    {"GTAO_HALF_RES", "1"},
    {"SSR_QUALITY", "off"},
    {"SSGI_QUALITY", "off"},
    {"CONTACT_SHADOWS", "0"},
    {"PCSS", "0"},
    {"FXAA", "0"},
    {"SMAA", "off"},
    {"HIDE_LENS_FLARE", "1"},
};

static const PresetPair kLow[] = {
    {"OUTPUT_RES", "1920x1080"},
    {"RENDER_SCALE", "75"},
    {"DYNAMIC_RES", "1"},
    {"SCENE_UPSCALER", "fsr3"},
    {"DLSS", "balanced"},
    {"FPS_LIMIT", "30"},
    {"ANISO", "4"},
    {"SHADOW_RES", "512"},
    {"SHADOW_SCALE", "1"},
    {"SHADOW_RANGE", "100"},
    {"GRASS_RANGE", "100"},
    {"DRAW_DISTANCE", "off"},
    {"DISTANCE_FADE", "0"},
    {"GTAO_QUALITY", "off"},
    {"GTAO_HALF_RES", "1"},
    {"SSR_QUALITY", "off"},
    {"SSGI_QUALITY", "off"},
    {"CONTACT_SHADOWS", "0"},
    {"PCSS", "0"},
    {"FXAA", "1"},
    {"SMAA", "off"},
    {"HIDE_LENS_FLARE", "0"},
};

static const PresetPair kOriginal[] = {
    {"OUTPUT_RES", "1920x1080"},
    {"RENDER_SCALE", "game"},
    {"DYNAMIC_RES", "1"},
    {"SCENE_UPSCALER", "off"},
    {"DLSS", "dlaa"},
    {"FPS_LIMIT", "30"},
    {"ANISO", "game"},
    {"SHADOW_RES", "game"},
    {"SHADOW_SCALE", "1"},
    {"SHADOW_RANGE", "100"},
    {"GRASS_RANGE", "100"},
    {"DRAW_DISTANCE", "off"},
    {"DISTANCE_FADE", "0"},
    {"GTAO_QUALITY", "off"},
    {"GTAO_HALF_RES", "0"},
    {"SSR_QUALITY", "off"},
    {"SSGI_QUALITY", "off"},
    {"CONTACT_SHADOWS", "0"},
    {"PCSS", "0"},
    {"FXAA", "1"},
    {"SMAA", "off"},
    {"HIDE_LENS_FLARE", "0"},
};

static const PresetPair kHigh[] = {
    {"OUTPUT_RES", "2560x1440"},
    {"RENDER_SCALE", "100"},
    {"DYNAMIC_RES", "0"},
    {"SCENE_UPSCALER", "fsr3"},
    {"DLSS", "quality"},
    {"FPS_LIMIT", "60"},
    {"ANISO", "16"},
    {"SHADOW_RES", "1024"},
    {"SHADOW_SCALE", "2"},
    {"SHADOW_RANGE", "150"},
    {"GRASS_RANGE", "150"},
    {"DRAW_DISTANCE", "balanced"},
    {"DISTANCE_FADE", "1"},
    {"GTAO_QUALITY", "medium"},
    {"GTAO_HALF_RES", "1"},
    {"SSR_QUALITY", "low"},
    {"SSGI_QUALITY", "off"},
    {"CONTACT_SHADOWS", "50"},
    {"PCSS", "100"},
    {"FXAA", "1"},
    {"SMAA", "off"},
    {"HIDE_LENS_FLARE", "0"},
};

static const PresetPair kSavage[] = {
    {"OUTPUT_RES", "3840x2160"},
    {"RENDER_SCALE", "100"},
    {"DYNAMIC_RES", "0"},
    {"SCENE_UPSCALER", "off"},
    {"DLSS", "dlaa"},
    {"FPS_LIMIT", "60"},
    {"ANISO", "16"},
    {"SHADOW_RES", "2048"},
    {"SHADOW_SCALE", "2"},
    {"SHADOW_RANGE", "250"},
    {"GRASS_RANGE", "250"},
    {"DRAW_DISTANCE", "extended"},
    {"DISTANCE_FADE", "1"},
    {"GTAO_QUALITY", "high"},
    {"GTAO_HALF_RES", "0"},
    {"SSR_QUALITY", "high"},
    {"SSGI_QUALITY", "medium"},
    {"CONTACT_SHADOWS", "80"},
    {"PCSS", "150"},
    {"FXAA", "1"},
    {"SMAA", "off"},
    {"HIDE_LENS_FLARE", "0"},
};

static const PresetPair kHandheld[] = {
    {"OUTPUT_RES", "1280x800"},
    {"RENDER_SCALE", "game"},
    {"DYNAMIC_RES", "1"},
    {"SCENE_UPSCALER", "fsr3"},
    {"DLSS", "quality"},
    {"FPS_LIMIT", "40"},
    {"ANISO", "8"},
    {"SHADOW_RES", "512"},
    {"SHADOW_SCALE", "1"},
    {"SHADOW_RANGE", "100"},
    {"GRASS_RANGE", "100"},
    {"DRAW_DISTANCE", "off"},
    {"DISTANCE_FADE", "0"},
    {"GTAO_QUALITY", "low"},
    {"GTAO_HALF_RES", "1"},
    {"SSR_QUALITY", "off"},
    {"SSGI_QUALITY", "off"},
    {"CONTACT_SHADOWS", "0"},
    {"PCSS", "0"},
    {"FXAA", "1"},
    {"SMAA", "off"},
    {"HIDE_LENS_FLARE", "0"},
};

#define ARRAY_LEN(a) (sizeof(a) / sizeof *(a))
static const GfxPreset kPresets[] = {
    {"potato",   kPotato,   ARRAY_LEN(kPotato)},
    {"low",      kLow,      ARRAY_LEN(kLow)},
    {"original", kOriginal, ARRAY_LEN(kOriginal)},
    {"high",     kHigh,     ARRAY_LEN(kHigh)},
    {"savage",   kSavage,   ARRAY_LEN(kSavage)},
    {"handheld", kHandheld, ARRAY_LEN(kHandheld)},
};

static const GfxPreset *find_preset(const char *name) {
    if (!name || !*name) return NULL;
    for (size_t i = 0; i < ARRAY_LEN(kPresets); i++)
        if (!strcmp(name, kPresets[i].name)) return &kPresets[i];
    return NULL;
}

int gfx_preset_apply(const char *name) {
    const GfxPreset *p = find_preset(name);
    if (!p) return 0;
    for (size_t i = 0; i < p->count; i++) {
        char env[64];
        snprintf(env, sizeof env, "TOTK_%s", p->pairs[i].key);
        cfg_set(env, p->pairs[i].value);
    }
    cfg_set("TOTK_GFX_PRESET", p->name);
    rt_log("gfx_presets: applied preset '%s' (%zu settings)", p->name, p->count);
    return cfg_save();
}

int gfx_preset_preview(const char *name, char *out, size_t cap) {
    if (!out || !cap) return 0;
    *out = 0;
    const GfxPreset *p = find_preset(name);
    if (!p) return 0;
    size_t used = 0;
    for (size_t i = 0; i < p->count && used < cap; i++) {
        char env[64], low[64];
        snprintf(env, sizeof env, "TOTK_%s", p->pairs[i].key);
        const char *now = cfg_stored(env);
        if (now && !strcmp(now, p->pairs[i].value)) continue;
        size_t k = 0;
        for (; p->pairs[i].key[k] && k + 1 < sizeof low; k++) {
            char c = p->pairs[i].key[k];
            low[k] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
        }
        low[k] = 0;
        used += (size_t)snprintf(out + used, cap - used, "%s%s = %s (%s)", used ? "\n" : "", low, p->pairs[i].value,
                                 (now && *now) ? now : "-");
    }
    return 1;
}

const char *gfx_preset_current(void) {
    for (size_t i = 0; i < ARRAY_LEN(kPresets); i++) {
        const GfxPreset *p = &kPresets[i];
        int match = 1;
        for (size_t j = 0; j < p->count; j++) {
            char env[64];
            snprintf(env, sizeof env, "TOTK_%s", p->pairs[j].key);
            const char *now = cfg_stored(env);
            if (!now || strcmp(now, p->pairs[j].value)) {
                match = 0;
                break;
            }
        }
        if (match) return p->name;
    }
    return "custom";
}

int gfx_low_ram_enabled(void) {
    return cfg_bool("TOTK_LOW_RAM");
}
