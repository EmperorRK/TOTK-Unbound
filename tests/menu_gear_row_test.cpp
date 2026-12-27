// Equipment totals and spacing as an Inventory+ row expands.
#include "ui/gear_row.h"
#include <cassert>

static float measure(const char *text, float size, bool bold) {
    return std::strlen(text) * size * (bold ? .64f : .56f);
}

static void check_spacing(const char *title, const char *uses, const char *total) {
    using namespace gear_row;
    for (int step = 0; step <= 100; ++step) {
        const float f = step / 100.f;
        const auto c = columns(f, title, uses, total, measure);
        const float edge = right - measure(total, c.strength_size, true);
        assert(left + measure(title, c.title_size, f > .5f) + 15.99f <= edge);
        assert(c.bar >= 72 && c.bar <= 210);
        if (f > .5f) assert(left + c.bar + gap + measure(uses, c.uses_size, false) + 15.99f <= edge);
    }
}

int main() {
    using namespace gear_row;
    ItemData sword{}, horn{};
    std::strcpy(sword.name, "Sword");
    sword.power = 30;
    sword.fuse_power = 28;
    sword.fuse_times = 2;
    horn.fuse_power = 44;
    auto s = strength(ITEM_WEAPON, sword, &horn, "", 0);
    assert(s.show_base && s.base == 28 && s.attached == 88 && s.total == 116);
    s = strength(ITEM_WEAPON, sword, &horn, "AttackUpPlus", 10);
    assert(s.base == 28 && s.attached == 88 && s.total == 126);
    s = strength(ITEM_WEAPON, sword, nullptr, "DurabilityUp", 10);
    assert(!s.show_base && s.total == 28 && s.attached == 0);
    s = strength(ITEM_SHIELD, sword, &horn, "GuardUp", 5);
    assert(!s.show_base && s.total == 35 && s.attached == 0);
    s = strength(ITEM_BOW, sword, nullptr, "AttackUp", 5);
    assert(!s.show_base && s.total == 35);
    sword.fuse_power = 0;
    assert(strength(ITEM_WEAPON, sword, &horn, "", 0).base == 30);
    sword.power = -1;
    s = strength(ITEM_WEAPON, sword, &horn, "", 0);
    assert(!s.show_base && s.total == -1);

    check_spacing("White-Maned Lynel Reaper", "60 / 145", "116");
    check_spacing("A much longer localized weapon name with a modifier", "1099 / 1234", "1236");
    check_spacing("Sword", "1234567890 / 1234567890", "1234567890");
    check_spacing("Unknown", "", "");
    const auto normal = columns(1, "Sword", "8 / 12", "25", measure);
    assert(normal.bar == 210 && normal.title_size == 24 && normal.uses_size == 16 && normal.strength_size == 40);
}
