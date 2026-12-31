// The numbers in an Inventory+ equipment row and the space they share with its title and durability bar.
#pragma once
#include <algorithm>
#include <cstring>

#include "item_pouch.h"

namespace gear_row {

struct Strength {
    int base, attached, total;
    bool show_base;
};

inline Strength strength(int tab, const ItemData &item, const ItemData *part, const char *bonus, int value) {
    // The inventory counts a melee weapon's own contribution using its power as a fused part.
    const bool weapon = tab == ITEM_WEAPON;
    const int base = weapon && item.power >= 0 && item.fuse_power > 0 ? item.fuse_power : item.power;
    const int attached = weapon && part ? (int)(part->fuse_power * item.fuse_times) : 0;
    const int extra = !std::strncmp(bonus, "AttackUp", 8) || !std::strncmp(bonus, "GuardUp", 7) ? value : 0;
    return {base, attached, base < 0 ? -1 : base + attached + extra, weapon && part && item.name[0] && base >= 0};
}

inline float fit(float size, float width, float room) {
    return width > room ? size * room / width : size;
}

constexpr float left = 172, right = 536, gap = 12;

struct Columns {
    float title_size, bar, uses_size, strength_size;
};

template<class Measure>
Columns columns(float focus, const char *title, const char *uses, const char *strength, Measure wide) {
    const float title_size = 20 + 4 * focus, strength_size = 25 + 15 * focus;
    const float title_width = wide(title, title_size, focus > .5f);
    const float strength_width = wide(strength, strength_size, true);
    const float uses_width = wide(uses, 16, false);
    // Keep a gap on each side of the count. Shorten the bar before shrinking the digits.
    const float room = right - left - 16 - std::min(strength_width, 112.f);
    const float reserved = uses_width * std::min(2 * focus, 1.f);   // make room before the count fades in
    const float bar = std::clamp(room - gap - reserved, 72.f, 150 + 60 * focus);
    return {fit(title_size, title_width, std::min(room, 300.f)), bar,
            fit(16, uses_width, room - bar - gap), fit(strength_size, strength_width, 112)};
}

}   // namespace gear_row
