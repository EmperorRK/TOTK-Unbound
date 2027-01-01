// The colors of our screens over the game's inventory (inv_theme): the text, its quieter steps, the signal colors and the
// page behind them, all made from three colors. No game and no Dear ImGui in here, so tests/pouch_theme_test.cpp builds it alone.
#pragma once
#include <math.h>
#include <string.h>

extern "C" {
#include "menu_palette.h"
}

namespace pouch_theme {

struct Theme {
    unsigned ink, dim, low;        // text, quieter text, what cannot be chosen
    unsigned accent, more, less;   // levels and marks, a gain, a loss
    unsigned page;                 // behind it all, and the letters on a solid button
    float veil;                    // how much of the page's color lies over the world behind Link, 0..1
    bool light;
};

inline unsigned mix(unsigned a, unsigned b, float k) {
    unsigned out = 0;
    for (int s = 0; s <= 16; s += 8) out |= (unsigned)lroundf((a >> s & 255) * (1 - k) + (b >> s & 255) * k) << s;
    return out;
}
// Relative luminance and the contrast of two colors, as WCAG 2 defines them.
inline float luminance(unsigned rgb) {
    const auto line = [](unsigned c) { const float v = c / 255.f; return v <= .04045f ? v / 12.92f : powf((v + .055f) / 1.055f, 2.4f); };
    return .2126f * line(rgb >> 16 & 255) + .7152f * line(rgb >> 8 & 255) + .0722f * line(rgb & 255);
}
inline float contrast(unsigned a, unsigned b) {
    const float x = luminance(a), y = luminance(b);
    return (fmaxf(x, y) + .05f) / (fminf(x, y) + .05f);
}
// A color of its own, such as a weapon type's, taken toward the text's color until it shows on the page.
inline unsigned readable(const Theme &t, unsigned rgb, float want = 3) {
    for (int i = 0; i < 10 && contrast(rgb, t.page) < want; i++) rgb = mix(rgb, t.ink, .15f);
    return rgb;
}

// The game's own cream on dark green; the values its inventory is drawn with.
inline constexpr Theme DARK = {0xF6EFD9, 0xCDD2C6, 0x94A5A3, 0xF4B740, 0x86DDB6, 0xFFB09A, 0x0D1A19, 0, false};

inline Theme of(unsigned page, unsigned ink, unsigned accent) {
    Theme t = {};
    t.page = page, t.ink = ink, t.accent = accent;
    t.light = luminance(page) > luminance(ink);
    t.dim = mix(ink, page, .18f), t.low = mix(ink, page, .42f);
    t.more = readable(t, t.light ? 0x1B7A4B : DARK.more, 4.5f), t.less = readable(t, t.light ? 0xB23C1C : DARK.less, 4.5f);
    t.veil = .82f;   // dark text on a dark cave behind Link, or the other way round, could not be read
    return t;
}

// name: inv_theme. colors: inv_colors, "page,text,accent". menu: the settings menu's palette (menu_palette.h).
inline Theme pick(const char *name, const char *colors, const uint32_t *menu) {
    if (name && !strcmp(name, "light")) return of(0xF4F4F0, 0x20302F, 0x935800);
    if (name && !strcmp(name, "menu") && menu) return of(menu[0], menu[5], menu[7]);
    uint32_t own[MENU_PALETTE_SLOTS];
    if (name && !strcmp(name, "custom") && colors && menu_palette_parse(colors, own) == 3) return of(own[0], own[1], own[2]);
    return DARK;
}

}   // namespace pouch_theme
