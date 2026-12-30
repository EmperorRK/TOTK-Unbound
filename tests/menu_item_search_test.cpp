// Filter the same kinds of pouch snapshots the item screen receives, with gaps in the game's grid.
#include "ui/item_search.h"
#include "ui/material_scroll.h"
#include <cassert>
#include <cstdio>

static bool enabled;
extern "C" int cfg_bool(const char *) { return enabled; }

int main() {
    static ItemPouch all, shown;
    all.tab = ITEM_MATERIAL;
    all.count = 55;
    all.equipped = -1;
    for (int i = 0; i < all.count; ++i) {
        all.item[i].slot = 2 * i + 3;
        std::strcpy(all.item[i].actor, i % 3 == 0 ? "fruit" : "herb");
    }
    const auto name = [](const char *actor) { return !std::strcmp(actor, "fruit") ? "Bright Apple" : "Wild Herb"; };
    const auto search = [&](const char *query, int keep) {
        shown = all;
        return item_search::filter(shown, query, keep, name);
    };
    int at = search("brt apl", 5);
    assert(shown.count == 19 && at == 0);
    for (int i = 0; i < shown.count; i++) assert(item_search::slot(shown, i) == 6 * i + 3);

    MaterialScroll stick;
    at = stick.step(0, 1, at, shown.count, 8);
    assert(at == 8 && item_search::slot(shown, at) == 51);
    assert(stick.step(79000000, 1, at, shown.count, 8) == at);
    at = stick.step(80000000, 1, at, shown.count, 8);
    assert(at == 16 && item_search::slot(shown, at) == 99);
    assert(stick.step(160000000, 1, at, shown.count, 8) == at);
    assert(stick.step(170000000, -1, at, shown.count, 8) == 8);
    assert(MaterialScroll{}.step(0, 1, 15, shown.count, 8) == 18);

    // Clearing keeps the selected item, even though its visible index has changed.
    at = search("", item_search::slot(shown, at));
    assert(at == 48 && shown.count == all.count && item_search::slot(shown, at) == 99);
    assert(!std::memcmp(&shown, &all, sizeof all));
    at = search("apxle", 99);
    assert(at == 16 && shown.count == 19);
    at = search("zzzzzz", 99);
    assert(shown.count == 0 && item_search::slot(shown, at) == -1);
    assert(stick.step(250000000, 1, at, shown.count, 8) == 0);
    assert(search("", 99) == 48 && shown.count == all.count);

    all.tab = ITEM_WEAPON;
    all.count = 4;
    all.equipped = 2;
    std::strcpy(all.item[2].name, "Amber Sword");
    std::strcpy(all.item[3].name, "Amber Spear");
    at = search("amber", 9);
    assert(at == 1 && shown.count == 2 && shown.equipped == 0 && item_search::slot(shown, at) == 9);
    assert(search("spear", 7) == 0 && shown.equipped == -1 && item_search::slot(shown, 0) == 9);
    all.count--;   // the last matching item was used
    assert(search("spear", 9) == 0 && !shown.count && shown.equipped == -1);
    assert(search("", 7) == 2 && shown.equipped == 2);

    // Pinyin search on Chinese item names (joined, spaced, partial syllable, initials, and ü/v/u).
    all.tab = ITEM_MATERIAL;
    all.count = 3;
    all.equipped = -1;
    for (int i = 0; i < 3; i++) all.item[i] = Item{};
    all.item[0].slot = 10; std::strcpy(all.item[0].name, "\xe9\xb2\x88\xe9\xb1\xbc");         // 鲈鱼 (luyu)
    all.item[1].slot = 11; std::strcpy(all.item[1].name, "\xe7\x83\xa4\xe9\xb2\x88\xe9\xb1\xbc"); // 烤鲈鱼 (kaoluyu)
    all.item[2].slot = 12; std::strcpy(all.item[2].name, "\xe7\xbb\xbf\xe5\xae\x9d\xe7\x9f\xb3"); // 绿宝石 (lvbaoshi)
    search("luyu", -1);
    assert(shown.count == 0);
    enabled = true;
    assert(search("luyu", -1) == 0 && shown.count == 2);
    assert(search("kaoluyu", -1) == 0 && shown.count == 1 && shown.item[0].slot == 11);
    assert(search("yu", -1) == 0 && shown.count == 2);
    assert(search("kly", -1) == 0 && shown.count == 1 && shown.item[0].slot == 11);
    assert(search("lvbaoshi", -1) == 0 && shown.count == 1 && shown.item[0].slot == 12);
    assert(search("lubaoshi", -1) == 0 && shown.count == 1 && shown.item[0].slot == 12);
    std::puts("item search, original slots, filtered scrolling, clearing, empty results, fused equipment and pinyin");
}
