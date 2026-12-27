// The armor screen's rules (runtime/ui/armor_rows.h) without a game:
// clang -c -Iruntime runtime/armor_splits.c -o splits.o && clang++ -std=c++20 -Iruntime tests/armor_rows_test.cpp splits.o
// -o <out> && <out>
#include "ui/armor_rows.h"

#include <set>
#include <stdio.h>
#include <stdlib.h>

using namespace armor_rows;
static int checks, fails;
#define CHECK(x) (checks++, (x) ? 0 : (fails++, printf("FAIL line %d: %s\n", __LINE__, #x)))

static Names names(const char *head, const char *body, const char *legs) {
    Names n;
    const char *all[] = {head, body, legs};
    for (int p = 0; p < ARMOR_PARTS; p++) strcpy(n.actor[p], all[p]);
    return n;
}
static bool costume(const char *a) { return strstr(a, "Costume") != nullptr; }

int main() {
    CHECK(flip(0, -1, 1) == -1 && flip(5, 4, 1) == 0 && flip(5, 0, -1) == 4 && flip(1, 0, 1) == 0);
    CHECK(flip(5, -1, 1) == 0 && flip(5, -1, -1) == 4 && flip(5, -1, 2) == 1 && flip(3, 1, -4) == 0);
    for (int most = 3; most <= 4; most++)
        for (int n = 0; n < 14; n++)
            for (int at = -1; at < n; at++) {
                std::set<int> seen;
                int shown_ones = 0;
                for (int k = -6; k <= 6; k++) {
                    const int i = beside(n, at, k, most);
                    if (i < 0) continue;
                    shown_ones++;
                    seen.insert(i);
                    CHECK(i < n && i != at && k && abs(k) <= most && i == flip(n, at, k));
                }
                CHECK((int)seen.size() == shown_ones && shown_ones == std::min(2 * most, at < 0 ? n : n - 1));   // each piece once
            }
    std::vector<Effect> fx;
    add_effects(fx, {{"Cold", 1}, {"Attack", 2}, {"Cold", 1}});   // named twice by one piece: one level
    CHECK(fx.size() == 2 && fx[0].level == 1 && fx[1].text == "Attack");
    add_effects(fx, {{"Cold", 1}, {"Disguise", -1}});
    CHECK(fx.size() == 3 && fx[0].level == 2 && fx[1].level == 1 && fx[2].sign == -1);
    for (int i = 0; i < 3; i++) add_effects(fx, {{"Cold", 1}});
    CHECK(fx[0].level == 3);
    std::vector<bool> named;
    CHECK(fit({100, 100, 100}, {30, 0, 30}, 300, named) == 300 && named == std::vector<bool>({true, true, true}));
    CHECK(fit({100, 100, 100}, {30, 0, 30}, 240, named) == 230 && named == std::vector<bool>({true, true, false}));
    CHECK(fit({100, 100, 100}, {30, 0, 30}, 90, named) == 160 && named == std::vector<bool>({false, true, false}));   // no sign: words stay
    CHECK(fit({}, {}, 10, named) == 0 && named.empty());
    const Names worn = names("Hat", "Shirt", "Boots"), none;
    Names pick;
    choose(pick, worn, ARMOR_HEAD, "Helmet", costume);
    choose(pick, worn, ARMOR_LOWER, "Greaves", costume);
    CHECK(same(pick, names("Helmet", "", "Greaves")) && same(shown(worn, pick), names("Helmet", "Shirt", "Greaves")));
    choose(pick, worn, ARMOR_HEAD, "Hat", costume);   // back at what he wears
    CHECK(same(pick, names("", "", "Greaves")));
    choose(pick, worn, ARMOR_UPPER, "Costume", costume);
    CHECK(same(pick, names("", "Costume", "")));
    choose(pick, worn, ARMOR_HEAD, "Helmet", costume);
    CHECK(same(pick, names("Helmet", "", "")));
    CHECK(same(shown(worn, none), worn) && same(shown(none, worn), worn));
    std::vector<Outfit> all(2);
    all[0].wear = names("Helmet", "Plate", "Greaves"), all[1].wear = names("Hat", "Coat", "");
    CHECK(find(all, worn) == -1 && find(all, names("Helmet", "Plate", "Greaves")) == 0 && find(all, names("Hat", "Coat", "Boots")) == 1);
    CHECK(same(picks_of(all[1], worn), names("", "Coat", "")));

    // armor that comes apart
    std::set<std::string> groups;
    int splits = 0;
    for (; armor_split(splits); splits++) {
        CHECK(armor_split(splits)->gone[0] && groups.insert(armor_split(splits)->name).second);
        uint64_t bits[ARMOR_SPLIT_WORDS] = {};
        armor_split_add(bits, (std::string("G_ZGW_") + armor_split(splits)->name).c_str());
        CHECK(bits[splits / 64] == 1ull << splits % 64 && !bits[1 - splits / 64]);
    }
    CHECK(splits == 72 && !armor_split(-1));
    uint64_t none_of[ARMOR_SPLIT_WORDS] = {};
    armor_split_add(none_of, "G_Skin"), armor_split_add(none_of, "G_ZGW_Armor_049_P"), armor_split_add(none_of, "");
    CHECK(!none_of[0] && !none_of[1]);
    ArmorPiece pc[ARMOR_PARTS] = {};
    CHECK(split_of(pc, worn, ARMOR_UPPER, costume).split == -1);
    armor_split_add(pc[ARMOR_UPPER].splits, "G_ZGW_Armor_001_U");
    armor_split_add(pc[ARMOR_HEAD].splits, "G_ZGW_Armor_200_H");
    const int skirt = split_of(pc, worn, ARMOR_UPPER, costume).split, cloak = split_of(pc, worn, ARMOR_HEAD, costume).split;
    CHECK(skirt >= 0 && cloak >= 0 && !strcmp(armor_split(skirt)->name, "Armor_001_U") && !strcmp(armor_split(cloak)->name, "Armor_200_H"));
    CHECK(!split_of(pc, worn, ARMOR_UPPER, costume).hidden && split_of(pc, worn, ARMOR_LOWER, costume).split == -1);
    CHECK(split_of(pc, worn, ARMOR_PARTS, costume).split == -1);   // an outfit says only what is hidden
    armor_split_add(pc[ARMOR_LOWER].hides, "G_ZGW_Armor_001_U");
    for (int part : {(int)ARMOR_UPPER, (int)ARMOR_LOWER, (int)ARMOR_PARTS}) {
        const Split s = split_of(pc, worn, part, costume);
        CHECK(s.split == skirt && s.on == ARMOR_UPPER && s.hidden);
    }
    CHECK(split_of(pc, worn, ARMOR_HEAD, costume).split == cloak && !split_of(pc, worn, ARMOR_HEAD, costume).hidden);
    armor_split_add(pc[ARMOR_UPPER].hides, "G_ZGW_Armor_200_H");
    CHECK(split_of(pc, worn, ARMOR_HEAD, costume).hidden && split_of(pc, worn, ARMOR_UPPER, costume).split == skirt);
    CHECK(split_of(pc, names("Hat", "Costume", "Boots"), ARMOR_UPPER, costume).split == -1);
    // a saved outfit's name is its own; a series or the outfit itself may have it
    std::vector<Outfit> sets(3);
    sets[0].title = "Rain", sets[0].set = 0, sets[1].title = "Rain 2", sets[1].set = 4, sets[2].title = "Zora";
    CHECK(unique(sets, "Rain", 7) == "Rain 3" && unique(sets, "Rain", 0) == "Rain" && unique(sets, "Zora", 7) == "Zora" && unique(sets, "Sun", 7) == "Sun");
    printf("%d checks, %d failures\n", checks, fails);
    return fails != 0;
}
