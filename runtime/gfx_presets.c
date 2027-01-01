// One-click graphics quality presets ("Potato" through "Savage" + PC Handheld) and "Use less RAM" mode.
//
// A preset replaces settings the player may have tuned for hours. So the first one keeps what was there in
// gfx_preset_own, a line of totk.ini, and the name "own" brings exactly that back, also after a restart.
#include "gfx_presets.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfg_own.h"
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

enum { NAME_MAX_LEN = 64, OWN_MAX_LEN = 4096 };

static const GfxPreset *find_preset(const char *name) {
    for (size_t i = 0; name && i < ARRAY_LEN(kPresets); i++)
        if (!strcmp(name, kPresets[i].name)) return &kPresets[i];
    return NULL;
}

static const char *setting_name(const char *key, char out[NAME_MAX_LEN]) {
    snprintf(out, NAME_MAX_LEN, "TOTK_%s", key);
    return out;
}

// What the preset gives a setting on this PC. DLSS stays where it can run, as in "Recommended for this PC"
// (cfg_device.c), and FSR 4 where the player has it on: FSR 3 is for everyone else. Original keeps the console's scaling.
static const char *preset_value(const GfxPreset *p, const PresetPair *pair) {
    if (strcmp(pair->key, "SCENE_UPSCALER") || !strcmp(p->name, "original")) return pair->value;
    if (!vk_upscaler_missing(UPSCALER_DLSS)) return "dlss";
    if (!strcmp(cfg_scene_upscaler(), "fsr4") && !vk_upscaler_missing(UPSCALER_FSR4)) return "fsr4";
    return pair->value;
}

// ---- the player's own settings: "OUTPUT_RES=2560x1440,ANISO=,..." with every setting of the presets. Nothing after the
// '=' means that the player had not set it. A character that could end a value is written as %XX.

static int plain_char(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c && strchr("._:+/-", c));
}

static void keep_own(void) {
    char text[OWN_MAX_LEN], name[NAME_MAX_LEN];
    size_t used = 0;
    for (size_t i = 0; i < ARRAY_LEN(kPotato); i++) {
        setting_name(kPotato[i].key, name);
        if (cfg_from_env(name)) continue;
        used += (size_t)snprintf(text + used, sizeof text - used, "%s%s=", used ? "," : "", kPotato[i].key);
        for (const char *v = cfg_stored_is_set(name) ? cfg_stored(name) : ""; *v && used + 64 < sizeof text; v++)
            used += (size_t)snprintf(text + used, sizeof text - used, plain_char(*v) ? "%c" : "%%%02X", (unsigned char)*v);
        if (used + 64 >= sizeof text) break;
    }
    cfg_set("TOTK_GFX_PRESET_OWN", text);
}

// The kept value of a setting: 1 with its text, "" for one that was not set. 0: nothing is kept for it.
static int own_value(const char *key, char *out, size_t cap) {
    const size_t n = strlen(key);
    for (const char *at = cfg_stored("TOTK_GFX_PRESET_OWN"); at; at = strchr(at, ',')) {
        at += *at == ',';
        if (strncmp(at, key, n) || at[n] != '=') continue;
        size_t used = 0;
        for (const char *v = at + n + 1; *v && *v != ',' && used + 1 < cap; v++) {
            char hex[3] = {0};
            if (*v == '%' && v[1] && v[2]) hex[0] = v[1], hex[1] = v[2], v += 2;
            out[used++] = hex[0] ? (char)strtol(hex, NULL, 16) : *v;
        }
        out[used] = 0;
        return 1;
    }
    return 0;
}

int gfx_preset_has_own(void) { return *cfg_stored("TOTK_GFX_PRESET_OWN") != 0; }

static int back_to_own(void) {
    static const char *const done[] = {"GFX_PRESET_OWN", "GFX_PRESET"};
    if (!gfx_preset_has_own()) return 0;
    for (size_t i = 0; i < ARRAY_LEN(kPotato); i++) {
        char value[256], name[NAME_MAX_LEN];
        if (!own_value(kPotato[i].key, value, sizeof value)) continue;
        if (*value) cfg_set(setting_name(kPotato[i].key, name), value);
        else cfg_reset(&kPotato[i].key, 1);
    }
    cfg_reset(done, ARRAY_LEN(done));
    rt_log("gfx_presets: the player's own settings are back");
    return cfg_save();
}

// ---- what the menu calls

int gfx_preset_apply(const char *name) {
    if (name && !strcmp(name, "own")) return back_to_own();
    const GfxPreset *p = find_preset(name);
    if (!p) return 0;
    if (!gfx_preset_has_own()) keep_own();
    for (size_t i = 0; i < p->count; i++) {
        char env[NAME_MAX_LEN];
        if (!cfg_from_env(setting_name(p->pairs[i].key, env))) cfg_set(env, preset_value(p, &p->pairs[i]));
    }
    cfg_set("TOTK_GFX_PRESET", p->name);
    rt_log("gfx_presets: applied preset '%s' (%zu settings)", p->name, p->count);
    return cfg_save();
}

int gfx_preset_preview(const char *name, char *out, size_t cap) {
    if (!out || !cap) return 0;
    *out = 0;
    const GfxPreset *p = find_preset(name);
    const int own = name && !strcmp(name, "own") && gfx_preset_has_own();
    if (!p && !own) return 0;
    size_t used = 0;
    for (size_t i = 0; i < ARRAY_LEN(kPotato) && used < cap; i++) {
        const char *key = kPotato[i].key, *then;
        char env[NAME_MAX_LEN], low[NAME_MAX_LEN], kept[256];
        if (cfg_from_env(setting_name(key, env))) continue;
        if (own) {
            if (!own_value(key, kept, sizeof kept)) continue;
            const char *device = cfg_device_default(key);   // a handheld has defaults of its own
            then = *kept ? kept : device ? device : cfg_meta(key)->def;
        } else {
            then = preset_value(p, &p->pairs[i]);
        }
        const char *now = cfg_stored(env);
        if (!strcmp(now, then)) continue;
        size_t k = 0;
        for (; key[k] && k + 1 < sizeof low; k++) low[k] = key[k] >= 'A' && key[k] <= 'Z' ? (char)(key[k] - 'A' + 'a') : key[k];
        low[k] = 0;
        used += (size_t)snprintf(out + used, cap - used, "%s%s = %s (%s)", used ? "\n" : "", low, *then ? then : "-", *now ? now : "-");
    }
    return 1;
}

const char *gfx_preset_current(void) {
    for (size_t i = 0; i < ARRAY_LEN(kPresets); i++) {
        const GfxPreset *p = &kPresets[i];
        size_t same = 0;
        for (; same < p->count; same++) {
            char env[NAME_MAX_LEN];
            if (cfg_from_env(setting_name(p->pairs[same].key, env))) continue;
            if (strcmp(cfg_stored(env), preset_value(p, &p->pairs[same]))) break;
        }
        if (same == p->count) return p->name;
    }
    return "custom";
}

int gfx_low_ram_enabled(void) {
    return cfg_bool("TOTK_LOW_RAM");
}
