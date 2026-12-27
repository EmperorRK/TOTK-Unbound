// Build the visible pouch from a fresh snapshot. Keep the game's sort order and original slots,
// including gaps left by missing items and locked abilities.
#pragma once
#include "item_pouch.h"
#include "ui/wardrobe.h"

namespace item_search {
template<class Name>
int filter(ItemPouch &pouch, const std::string &query, int keep_slot, Name name) {
    int kept = -1, best = 0, best_score = 10000;
    const int count = pouch.count, equipped = pouch.equipped;
    pouch.count = 0;
    pouch.equipped = -1;
    for (int i = 0; i < count; ++i) {
        const Item &it = pouch.item[i];
        const int score = query.empty() ? 0 : wardrobe::match(wardrobe::fold(it.name[0] ? it.name : name(it.actor)), query);
        if (score >= 10000) continue;
        if (score < best_score) best_score = score, best = pouch.count;
        if (it.slot == keep_slot) kept = pouch.count;
        if (i == equipped) pouch.equipped = pouch.count;
        if (i != pouch.count) pouch.item[pouch.count] = it;
        ++pouch.count;
    }
    return kept >= 0 ? kept : best;
}

inline int slot(const ItemPouch &pouch, int at) {
    return at >= 0 && at < pouch.count ? pouch.item[at].slot : -1;
}
}   // namespace item_search
