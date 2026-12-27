// What our screens over the game's inventory draw with (armor_screen.cpp, item_screen.cpp): a page of 1280 x 720 in the
// game's letters and signs. One screen is up at a time, and all of it is drawn by the thread that draws the menu.
#pragma once
#include <math.h>

#include <algorithm>
#include <vector>

#include "imgui.h"
#include "ui/game_art.h"

namespace pouch_draw {

struct Hit { ImVec2 a, b; int row, by, act; };   // act: the key it stands for, else a flip of the row
inline std::vector<Hit> hits;

inline ImDrawList *dl;
inline float S, X0, Y0, A;   // the page's scale, its corner, and how far the screen has faded in
inline uint64_t inv_seen_ns, inv_open_ns;   // shared across Armor and Item screens so tab switches never fade out/in
inline float inv_alpha(uint64_t now) {
    if (!inv_seen_ns || now - inv_seen_ns > 150000000ull) inv_open_ns = now;
    inv_seen_ns = now;
    return fminf(1.f, (now - inv_open_ns) / 55e6f);
}
enum : unsigned { INK = 0xF6EFD9, DIM = 0xCDD2C6, LOW = 0x94A5A3, GOLD = 0xF4B740, GREEN = 0x86DDB6, LESS = 0xFFB09A, NIGHT = 0x0D1A19 };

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
// Thin corner brackets around a selected item in a grid; dark behind so they stay legible over bright art.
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

// A key with what it does; returns where the next one starts. draw false: only the width.
inline float key(float x, float y, const char *name, const char *does, int act, bool draw = true) {
    const bool one = !name[1];
    const float w = one ? 26 : 14 + wide(name, 15, true), end = x + w + (*does ? 8 + wide(does, 18) : 0);
    if (draw) {
        dl->AddRectFilled(at(x, y - 19), at(x + w, y + 7), color(INK), (one ? 13 : 8) * S);
        say(x + w / 2, y - .6f, 15, NIGHT, name, true, .5f);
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

// The arrow beside Link that flips; dark behind it, so it also shows in front of fair hair and gold.
inline void arrow(float x, float y, int side, float a) {
    if (a <= .01f) return;
    const ImVec2 tip[3] = {at(x - side * 7, y - 15), at(x + side * 7, y), at(x - side * 7, y + 15)};
    dl->AddPolyline(tip, 3, color(NIGHT, .55f * a), 0, 11 * S);
    dl->AddPolyline(tip, 3, color(GOLD, a), 0, 5.5f * S);
}

// A shoulder bumper prompt (L / R): wider than a face button, with the outer top corner curved like a gamepad bumper.
inline void bumper(float x, float y, bool right) {
    const float w = 40, x0 = x, x1 = x + w, y0 = y - 18, y1 = y + 6;
    const float r_tl = right ? 4.f : 13.f, r_tr = right ? 13.f : 4.f, r_b = 4.f;
    const float pi = (float)M_PI;
    dl->PathClear();
    dl->PathArcTo(at(x0 + r_tl, y0 + r_tl), r_tl * S, pi, 1.5f * pi);
    dl->PathArcTo(at(x1 - r_tr, y0 + r_tr), r_tr * S, 1.5f * pi, 2.f * pi);
    dl->PathArcTo(at(x1 - r_b, y1 - r_b), r_b * S, 0.f, .5f * pi);
    dl->PathArcTo(at(x0 + r_b, y1 - r_b), r_b * S, .5f * pi, pi);
    dl->PathFillConvex(color(INK));
    say(x + w / 2 + (right ? -1.f : 1.f), y - .6f, 15, NIGHT, right ? "R" : "L", true, .5f);
}

// The inventory's tabs, the open one solid. L and R go to the one beside it.
inline void tabs(int open) {
    float x = 640 - 4 * 58;
    bumper(x - 76, 57, false), bumper(x + 8 * 58 + 36, 57, true);
    for (int i = 0; i < 9; i++, x += 58) sign((game_art::Sign)(game_art::SIGN_ARMOR + i), x, 49, 36, INK, i == open ? 1 : .36f);
}

}   // namespace pouch_draw
