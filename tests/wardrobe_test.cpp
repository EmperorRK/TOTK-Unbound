// Build with clang++ -std=c++17 -I runtime tests/wardrobe_test.cpp -o build/wardrobe_test.exe
#include "ui/wardrobe.h"
#include <cassert>
#include <cstdio>

int main() {
    ArmorPouch pouch = {};
    ArmorPiece pieces[ARMOR_POUCH_SIZE] = {};
    assert(wardrobe::group(pouch, pieces).empty());
    auto add = [&](const char *actor, const char *series, int rank = 1) {
        int i = pouch.count++;
        strcpy(pouch.actor[i], actor);
        strcpy(pieces[i].name, actor);
        strcpy(pieces[i].series, series);
        pieces[i].rank = rank;
    };
    add("A_Head", "Climb");
    add("B_Head", "Climb", 4);
    add("A_Upper", "Climb");
    add("CustomBoots", "Climb");
    pieces[2].nfx = 1;
    strcpy(pieces[2].fx[0], "ClimbSpeedUp");
    auto rows = wardrobe::group(pouch, pieces);
    assert(rows.size() == 1 && !rows[0].complete());
    assert(rows[0].best[ARMOR_HEAD] == 1 && rows[0].items.size() == 4);
    assert(wardrobe::fold(rows[0].search).find("climbspeedup") != std::string::npos);
    pieces[3].slot_tag = ARMOR_LOWER + 1;
    rows = wardrobe::group(pouch, pieces);
    assert(rows[0].complete() && rows[0].best[ARMOR_LOWER] == 3);
    pieces[3].slot_tag = 0;
    add("A_Lower", "Climb");
    add("Mask", "");
    add("Mask", "");
    add("Other", "None");
    rows = wardrobe::group(pouch, pieces);
    assert(rows.size() == 3 && rows[0].complete() && rows[1].items.size() == 2);
    assert(rows[0].items.size() == 5 && !rows[2].complete());
    while (pouch.count < ARMOR_POUCH_SIZE) add("Mask", "");
    rows = wardrobe::group(pouch, pieces);
    assert(rows[1].items.size() == ARMOR_POUCH_SIZE - 6);
    assert(rows[0].title == "Climbing");
    assert(wardrobe::fold(rows[0].search).find("climbing") != std::string::npos);
    pouch.count = 0;
    add("A_Head", "TestOutfit");
    add("A_Upper", "TestOutfit");
    strcpy(pieces[0].name, "Fluffy Cat Cowl");
    strcpy(pieces[1].name, "Fluffy Cat Mittens");
    rows = wardrobe::group(pouch, pieces);
    assert(rows[0].title == "Fluffy Cat" && rows[0].key == "s:TestOutfit");
    assert(rows[0].search.find("TestOutfit") != std::string::npos);
    assert(!strcmp(wardrobe::piece_label(rows[0], pieces[0].name), "Cowl"));
    assert(!strcmp(wardrobe::piece_label(rows[0], "Fluffy Catfish"), "Fluffy Catfish"));
    assert(!strcmp(wardrobe::piece_label(rows[0], "Fluffy Cat"), "Fluffy Cat"));
    strcpy(pieces[1].name, "Travel Shirt");
    assert(wardrobe::group(pouch, pieces)[0].title == "Test Outfit");
    pouch.count = 0;
    add("A_Head", "ThunderHelm");
    strcpy(pieces[0].name, "Lightning Helm");
    assert(wardrobe::group(pouch, pieces)[0].title == "Thunder Helm");
    add("A_Upper", "ThunderHelm");
    add("A_Lower", "ThunderHelm");
    strcpy(pieces[1].name, "Gerudo Royal Carcanet");
    strcpy(pieces[2].name, "Gerudo Royal Sarong");
    rows = wardrobe::group(pouch, pieces);
    assert(rows[0].title == "Gerudo Royal" && rows[0].key == "s:ThunderHelm");
    assert(rows[0].search.find("Lightning Helm") != std::string::npos);
    assert(!strcmp(wardrobe::piece_label(rows[0], pieces[0].name), "Lightning Helm"));
    strcpy(pieces[1].name, "Travel Shirt");
    strcpy(pieces[2].name, "Other Boots");
    assert(wardrobe::group(pouch, pieces)[0].title == "Thunder Helm");
    const std::string item = "climbing boots cold resistance";
    assert(wardrobe::match(item, "") == 0);
    assert(wardrobe::match(item, "climbing") < wardrobe::match(item, "clmb"));
    assert(wardrobe::match(item, "clmb bts") < 10000);
    assert(wardrobe::match(item, "boots clibing") < 10000);
    assert(wardrobe::match(item, "cold resistence") < 10000);
    assert(wardrobe::match(item, "  cold  boots ") < 10000);
    assert(wardrobe::match(item, "cold helmet") >= 10000);
    assert(wardrobe::shown_name("Armor_RedRibbon1_Upper") == "Red Ribbon");
    assert(wardrobe::shown_name("Armor_DefaultNude_Head") == "Default Nude");
    assert(wardrobe::shown_name("Climbing Boots") == "Climbing Boots");
    assert(wardrobe::shown_name("Armor_001_Head") == "Armor_001_Head");   // nothing to make words of

    // Multi-piece sets with alternate pieces for one slot (e.g. two heads or two uppers)
    // yield one outfit per distinct piece while still deduplicating upgraded copies.
    pouch = {};
    memset(pieces, 0, sizeof pieces);
    auto add_named = [&](const char *actor, const char *name, const char *series, int slot_tag, int rank = 1) {
        int i = pouch.count++;
        strcpy(pouch.actor[i], actor);
        strcpy(pieces[i].name, name);
        strcpy(pieces[i].series, series);
        pieces[i].slot_tag = slot_tag;
        pieces[i].rank = rank;
    };
    // Gerudo Royal: Lightning Helm (rank 1) + Gerudo Royal Tiara (rank 1 and rank 4) + Upper + Lower
    add_named("Armor_115_Head", "Lightning Helm", "ThunderHelm", ARMOR_HEAD + 1, 1);
    add_named("Armor_115B_Head", "Gerudo Royal Tiara", "ThunderHelm", ARMOR_HEAD + 1, 1);
    add_named("Armor_11503B_Head", "Gerudo Royal Tiara", "ThunderHelm", ARMOR_HEAD + 1, 4);
    add_named("Armor_115_Upper", "Gerudo Royal Carcanet", "ThunderHelm", ARMOR_UPPER + 1, 2);
    add_named("Armor_115_Lower", "Gerudo Royal Sarong", "ThunderHelm", ARMOR_LOWER + 1, 2);
    // Lobster: Earrings + Island Lobster Shirt (rank 2) + Lobster Bikini Top (rank 2) + Bottoms
    add_named("Armor_175_Head", "Lobster Earrings", "Lobster", ARMOR_HEAD + 1, 2);
    add_named("Armor_175_Upper", "Island Lobster Shirt", "Lobster", ARMOR_UPPER + 1, 2);
    add_named("Armor_175B_Upper", "Lobster Bikini Top", "Lobster", ARMOR_UPPER + 1, 2);
    add_named("Armor_175_Lower", "Lobster Bikini Bottoms", "Lobster", ARMOR_LOWER + 1, 2);
    // Single-slot multi-piece series (e.g. Divine Helms): never produces outfits (< 2 slots)
    add_named("Armor_HelmA_Head", "Helm A", "DivineHelms", ARMOR_HEAD + 1, 1);
    add_named("Armor_HelmB_Head", "Helm B", "DivineHelms", ARMOR_HEAD + 1, 1);
    // Unverified slot_tag == 0 is excluded when verified_slot is true
    add_named("Armor_175C_Upper", "Unverified Top", "Lobster", 0, 5);
    rows = wardrobe::group(pouch, pieces);
    assert(rows.size() == 3);
    for (const auto &g : rows) {
        auto v = wardrobe::variants(g, pouch, pieces, true);
        if (g.key == "s:ThunderHelm") {
            // Highest-rank head (Tiara rank 4, index 2) comes first, then Lightning Helm (index 0)
            assert(v.size() == 2);
            assert(v[0] == (std::array<int, ARMOR_PARTS>{2, 3, 4}));
            assert(v[1] == (std::array<int, ARMOR_PARTS>{0, 3, 4}));
        } else if (g.key == "s:Lobster") {
            // Both verified tops appear; the unverified slot_tag==0 piece is skipped
            assert(v.size() == 2);
            assert(v[0] == (std::array<int, ARMOR_PARTS>{5, 6, 8}));
            assert(v[1] == (std::array<int, ARMOR_PARTS>{5, 7, 8}));
        } else if (g.key == "s:DivineHelms") {
            assert(v.empty());
        } else {
            assert(false);
        }
    }
    // Combinatorial limit caps multi-slot products cleanly
    pouch = {};
    memset(pieces, 0, sizeof pieces);
    for (int i = 0; i < 4; i++) {
        char a[32], n[32];
        snprintf(a, sizeof a, "Armor_M%d_Head", i), snprintf(n, sizeof n, "Head %d", i);
        add_named(a, n, "Many", ARMOR_HEAD + 1, 1);
        snprintf(a, sizeof a, "Armor_M%d_Upper", i), snprintf(n, sizeof n, "Upper %d", i);
        add_named(a, n, "Many", ARMOR_UPPER + 1, 1);
    }
    rows = wardrobe::group(pouch, pieces);
    assert(rows.size() == 1);
    assert(wardrobe::variants(rows[0], pouch, pieces, true).size() == 16);
    assert(wardrobe::variants(rows[0], pouch, pieces, true, 5).size() == 5);
    puts("Armor grouping and fuzzy search tests passed");
}
