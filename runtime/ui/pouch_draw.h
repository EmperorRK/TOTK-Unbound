// What our screens over the game's inventory draw with (armor_screen.cpp, item_screen.cpp): a page of 1280 x 720 in the
// game's letters and signs. One screen is up at a time, and all of it is drawn by the thread that draws the menu.
#pragma once
#include <math.h>

#include <algorithm>
#include <vector>

#include "imgui.h"
#include "ui/game_art.h"
#include "ui/pouch_prompts.h"
#include "ui/pouch_theme.h"

extern "C" {
#include "cfg.h"
#include "input.h"
}

namespace pouch_draw {

enum { HIT_TAB = 5000 };   // plus the tab index 0..8 (Armor..System)

struct Hit { ImVec2 a, b; int row, by, act; };   // act: the key it stands for, else a flip of the row
inline std::vector<Hit> hits;

inline ImDrawList *dl;
inline float S, X0, Y0, A;   // the page's scale, its corner, and how far the screen has faded in
inline int active_prompts = PROMPTS_NINTENDO;
inline int active_pad_layout = PAD_LAYOUT_NINTENDO;
inline InputMap active_map{};

inline void refresh_prompts(void) {
    const char *pad_cfg = cfg_value("TOTK_PAD_LAYOUT");
    active_prompts = input_prompts_pick(cfg_value("TOTK_PROMPTS"), pad_cfg);
    const int open = input_pad_layout();
    active_pad_layout = open < 0 ? input_pad_layout_pick(pad_cfg, 0) : open;
    if (active_prompts == PROMPTS_PC) input_map_snapshot(&active_map);
}
inline pouch_prompts::Prompt resolve_prompt(const char *name) {
    return pouch_prompts::resolve(name, active_prompts, active_pad_layout, &active_map);
}
inline uint64_t inv_seen_ns, inv_open_ns;   // shared across Armor and Item screens so tab switches never fade out/in
inline float inv_alpha(uint64_t now) {
    if (!inv_seen_ns || now - inv_seen_ns > 150000000ull) inv_open_ns = now;
    inv_seen_ns = now;
    return fminf(1.f, (now - inv_open_ns) / 55e6f);
}
// The theme's colors (inv_theme), named after what they are in the default one; set before a screen is drawn (start_page).
inline pouch_theme::Theme theme = pouch_theme::DARK;
inline unsigned &INK = theme.ink, &DIM = theme.dim, &LOW = theme.low, &GOLD = theme.accent, &GREEN = theme.more, &LESS = theme.less, &NIGHT = theme.page;
// Takes the theme, and draws the background where nothing else does: on a tab without Link or an item (alone), and until they
// are there. In ui/menu.cpp, which has the settings menu's palette.
void start_page(bool alone);

inline ImU32 color(unsigned rgb, float a = 1) {
    return IM_COL32(rgb >> 16, rgb >> 8 & 255, rgb & 255, (int)(255 * std::clamp(a * A, 0.f, 1.f)));
}
inline ImVec2 at(float x, float y) { return ImVec2(X0 + x * S, Y0 + y * S); }
inline float wide(const char *str, float size, bool bold = false) { return game_art::width(str, size, bold) / S; }

// Text that gets smaller when it does not fit the room; returns its width.
inline float say(float x, float y, float size, unsigned rgb, const char *str, bool bold = false, float align = 0, float room = 0) {
    if (room > 0) {
        const float w = wide(str, size, bold);
        if (w > room) size *= fmaxf(.6f, room / w);
    }
    const ImVec2 p = at(x, y);
    return game_art::text(dl, p.x, p.y, size, color(rgb), str, bold, align) / S;
}
inline void sign(game_art::Sign which, float x, float y, float size, unsigned rgb, float a = 1) {
    const ImVec2 p = at(x, y);
    game_art::sign(dl, which, p.x, p.y, size * S, color(rgb, a));
}
// Thin corner brackets around a selected item in a grid; the page's color behind so they stay legible over any art.
inline void brackets(float x, float y, float rx, float ry, float arm = 10) {
    for (int sx = -1; sx <= 1; sx += 2)
        for (int sy = -1; sy <= 1; sy += 2) {
            const ImVec2 p[3] = {at(x + sx * (rx - arm), y + sy * ry), at(x + sx * rx, y + sy * ry), at(x + sx * rx, y + sy * (ry - arm))};
            dl->AddPolyline(p, 3, color(NIGHT, .55f), 0, 5.f * S);
            dl->AddPolyline(p, 3, color(INK, .92f), 0, 2.f * S);
        }
}
inline void check(float x, float y, float size) {
    const ImVec2 p[3] = {at(x - size * .5f, y), at(x - size * .12f, y + size * .36f), at(x + size * .5f, y - size * .4f)};
    dl->AddPolyline(p, 3, color(NIGHT, .8f), 0, size * .5f * S);
    dl->AddPolyline(p, 3, color(GREEN), 0, size * .24f * S);
}
inline void star(float x, float y, float r) {
    ImVec2 p[10];
    for (int i = 0; i < 10; i++) {
        const float a = (float)M_PI * (i / 5.f - .5f), d = i & 1 ? r * .45f : r;
        p[i] = at(x + d * cosf(a), y + d * sinf(a));
    }
    dl->AddConcavePolyFilled(p, 10, color(GOLD));
}

// PlayStation face button shapes drawn as crisp vectors inside a circular badge.
inline void draw_ps_shape(pouch_prompts::Shape shape, float cx, float cy, float r, unsigned rgb) {
    const ImU32 col = color(rgb);
    const float thick = fmaxf(1.5f, 2.2f * S);
    if (shape == pouch_prompts::SHAPE_PS_CIRCLE) {
        dl->AddCircle(at(cx, cy), r * S, col, 24, thick);
    } else if (shape == pouch_prompts::SHAPE_PS_CROSS) {
        const float d = r * .86f;
        dl->AddLine(at(cx - d, cy - d), at(cx + d, cy + d), col, thick);
        dl->AddLine(at(cx - d, cy + d), at(cx + d, cy - d), col, thick);
    } else if (shape == pouch_prompts::SHAPE_PS_TRIANGLE) {
        dl->AddTriangle(at(cx, cy - r * 1.05f), at(cx + r * 1.05f, cy + r * .82f), at(cx - r * 1.05f, cy + r * .82f), col, thick);
    } else if (shape == pouch_prompts::SHAPE_PS_SQUARE) {
        const float d = r * .82f;
        dl->AddRect(at(cx - d, cy - d), at(cx + d, cy + d), col, 0.f, 0, thick);
    }
}

inline float badge_width(const pouch_prompts::Prompt &p, float min_one = 26.f) {
    const bool one = p.shape != pouch_prompts::SHAPE_TEXT || !p.label[1];
    return one ? min_one : fmaxf(min_one, 14.f + wide(p.label, 15, true));
}

inline float draw_badge(float x, float y, const pouch_prompts::Prompt &p, unsigned bg = INK, unsigned fg = NIGHT, float h = 26.f) {
    const bool one = p.shape != pouch_prompts::SHAPE_TEXT || !p.label[1];
    const float w = badge_width(p, h), cy = y - 6.f, half = h * .5f;
    const float rad = p.pc_key ? 6.f : (one ? half : 8.f);
    dl->AddRectFilled(at(x, cy - half), at(x + w, cy + half), color(bg), rad * S);
    if (p.shape != pouch_prompts::SHAPE_TEXT) draw_ps_shape(p.shape, x + w * .5f, cy, h * .24f, fg);
    else say(x + w * .5f, y - .6f, 15, fg, p.label, true, .5f);
    return w;
}

// A key with what it does; returns where the next one starts. draw false: only the width.
inline float key(float x, float y, const char *name, const char *does, int act, bool draw = true) {
    const auto p = resolve_prompt(name);
    const float w = badge_width(p), end = x + w + (*does ? 8 + wide(does, 18) : 0);
    if (draw) {
        draw_badge(x, y, p);
        if (*does) say(x + w + 8, y, 18, INK, does);
        if (act) hits.push_back({at(x - 6, y - 26), at(end + 6, y + 14), 0, 0, act});
    }
    return end + (*does ? 30 : 7);
}

inline void shade(void) {
    const float w = X0 + S * 1280 + X0, h = Y0 + S * 720 + Y0;
    auto band = [&](float y0, float y1, float a0, float a1) {
        const ImU32 c0 = color(NIGHT, a0), c1 = color(NIGHT, a1);
        dl->AddRectFilledMultiColor(ImVec2(0, y0), ImVec2(w, y1), c0, c0, c1, c1);
    };
    band(0, Y0 + 60 * S, .86f, .45f), band(Y0 + 60 * S, Y0 + 120 * S, .45f, 0);
    band(Y0 + 560 * S, Y0 + 640 * S, 0, .45f), band(Y0 + 640 * S, h, .45f, .86f);
}

inline float mix(float a, float b, float k) { return a + (b - a) * k; }

// The arrow beside Link that flips; the page's color behind it, so it also shows in front of fair hair and gold.
inline void arrow(float x, float y, int side, float a) {
    if (a <= .01f) return;
    const ImVec2 tip[3] = {at(x - side * 7, y - 15), at(x + side * 7, y), at(x - side * 7, y + 15)};
    dl->AddPolyline(tip, 3, color(NIGHT, .55f * a), 0, 11 * S);
    dl->AddPolyline(tip, 3, color(GOLD, a), 0, 5.5f * S);
}

// A shoulder bumper prompt (L / R): wider than a face button, with the outer top corner curved like a gamepad bumper
// (or a keycap when PC prompts are active). anchor_right shifts wider PC labels leftward so they stay clear of the tabs.
inline float bumper(float x, float y, bool right, bool anchor_right = false, int act = 0) {
    const auto p = resolve_prompt(right ? "R" : "L");
    const float w = p.pc_key ? badge_width(p, 28.f) : fmaxf(40.f, 14.f + wide(p.label, 15, true));
    if (anchor_right) x += 40.f - w;
    if (p.pc_key) {
        draw_badge(x, y, p, INK, NIGHT, 26.f);
    } else {
        const float x0 = x, x1 = x + w, y0 = y - 18, y1 = y + 6;
        const float r_tl = right ? 4.f : 13.f, r_tr = right ? 13.f : 4.f, r_b = 4.f;
        const float pi = (float)M_PI;
        dl->PathClear();
        dl->PathArcTo(at(x0 + r_tl, y0 + r_tl), r_tl * S, pi, 1.5f * pi);
        dl->PathArcTo(at(x1 - r_tr, y0 + r_tr), r_tr * S, 1.5f * pi, 2.f * pi);
        dl->PathArcTo(at(x1 - r_b, y1 - r_b), r_b * S, 0.f, .5f * pi);
        dl->PathArcTo(at(x0 + r_b, y1 - r_b), r_b * S, .5f * pi, pi);
        dl->PathFillConvex(color(INK));
        say(x + w / 2 + (right ? -1.f : 1.f), y - .6f, 15, NIGHT, p.label, true, .5f);
    }
    if (act) hits.push_back({at(x - 6, y - 24), at(x + w + 6, y + 12), 0, 0, act});
    return x + w;
}

// The inventory's tabs, the open one solid. L and R, or clicking a tab icon, go to that page.
inline void tabs(int open, bool clickable = true) {
    float x = 640 - 4 * 58;
    bumper(x - 76, 57, false, true, clickable ? HIT_TAB + (open + 8) % 9 : 0);
    bumper(x + 8 * 58 + 36, 57, true, false, clickable ? HIT_TAB + (open + 1) % 9 : 0);
    for (int i = 0; i < 9; i++, x += 58) {
        sign((game_art::Sign)(game_art::SIGN_ARMOR + i), x, 49, 36, INK, i == open ? 1 : .36f);
        if (clickable && i != open) hits.push_back({at(x - 26, 25), at(x + 26, 73), 0, 0, HIT_TAB + i});
    }
}

}   // namespace pouch_draw
