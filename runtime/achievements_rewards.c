// Amiibo items as rewards for achievements (TOTK_ACH_REWARDS, off by default). No amiibo and no dump of one is read: these are
// items the game has anyway, all of them in its own amiibo list, and the game's own function puts them into the inventory
// (spawner.c spawner_gift).
//
// The game keeps a flag for each item Link has ever had, and that is what makes a reward come once per playthrough: an item
// with the flag is not given. So a save from before the reward gets it again, and there is nothing of our own to remember.
// An achievement belongs to a save profile, so its reward also waits until the running game has reached the goal itself.
#include "achievements.h"

#include <stdio.h>
#include <string.h>

#include "game_flags.h"
#include "host.h"
#include "platform/platform.h"
#include "spawner.h"

#define CLOTH(n) "Obj_SubstituteCloth_" #n
#define SET(n) "Armor_" #n "_Head", "Armor_" #n "_Upper", "Armor_" #n "_Lower"
static const struct { const char *id, *item[ACH_ITEMS + 1]; } kRewards[] = {
    {"paraglider", {CLOTH(27)}},
    {"autobuild", {CLOTH(33)}},
    {"purah_upgrades", {SET(210)}},
    {"temple_wind", {"Armor_182_Head", CLOTH(30)}},
    {"temple_fire", {"Armor_183_Head", CLOTH(29)}},
    {"temple_water", {"Armor_181_Head", CLOTH(31)}},
    {"temple_lightning", {"Armor_184_Head", CLOTH(32)}},
    {"temple_spirit", {CLOTH(38)}},
    {"all_sages", {CLOTH(51)}},
    {"solemn_vows", {CLOTH(49)}},
    {"dragon_tears", {SET(200)}},
    {"master_sword", {"Weapon_Sword_057", CLOTH(45)}},
    {"demon_king", {"Weapon_Lsword_057", CLOTH(35)}},
    {"shrine_75", {SET(215)}},
    {"shrine_152", {SET(230)}},
    {"lightroot_60", {CLOTH(41)}},
    {"lightroot_120", {SET(225)}},
    {"skyview_towers", {"Armor_220_Head", CLOTH(37)}},
    {"korok_441", {SET(205)}},
    {"korok_1000", {"Weapon_Sword_058", CLOTH(46)}},
    {"great_fairies", {CLOTH(39)}},
    {"stables_all", {CLOTH(40)}},
    {"wells_all", {CLOTH(48)}},
    {"bubbul_147", {CLOTH(43)}},
    {"gazette_all", {CLOTH(36)}},
    {"gleeok_first", {"Weapon_Bow_072"}},
    {"king_gleeok", {"Weapon_Lsword_060"}},
    {"lynel_hunter", {"Weapon_Lsword_059"}},
    {"kohga_final", {CLOTH(34)}},
    {"monster_medals", {CLOTH(53)}},
    {"hylian_shield", {"Weapon_Shield_057"}},
    {"hearts_20", {"Weapon_Sword_059"}},
    {"battery_max", {CLOTH(26)}},
    {"compendium_all", {CLOTH(28)}},
    {"legend_of_kingdom", {CLOTH(52)}},
};
#undef CLOTH
#undef SET

const char *const *ach_reward(int i) {
    static const char *const none[1];
    for (size_t k = 0; k < sizeof kRewards / sizeof *kRewards; k++)
        if (!strcmp(kRewards[k].id, ach_defs[i].id)) return kRewards[k].item;
    return none;
}

// Only the achievements' thread comes here.
static uint8_t given[ACH_MOST];    // a bit for each item given since the last load, in case the game does not flag one
static uint8_t news[ACH_MOST];     // the same, not told yet
static int asked = -1, asked_item; // what the spawner was asked for and has not answered
static const char *chest;          // the item in the chest that stands there
static int from_before;            // items for what a loaded save had already, not told yet

void ach_rewards_afresh(void) {
    memset(given, 0, sizeof given), memset(news, 0, sizeof news);
    chest = NULL, from_before = 0;
    if (asked >= 0) spawner_gift_forget(), asked = -1;
}

static bool had(AchRead read, const char *item, bool *known) {
    char name[80];
    uint32_t v = 0;
    snprintf(name, sizeof name, "IsGet.%s", item);
    *known = read('B', game_flag_hash(name), &v);
    return v != 0;
}

static void answered(int code) {
    const char *item = ach_reward(asked)[asked_item];
    const uint8_t bit = (uint8_t)(1u << asked_item);
    if (code == SPAWN_GIVEN) news[asked] |= bit;
    if (code == SPAWN_FULL) chest = item, ach_note_push_items(ACH_NOTE_CHEST, asked, bit);
    if (code != SPAWN_NO_SAVE) given[asked] |= bit;   // a refused one too: the next load tries it again
    asked = -1;
}

void ach_rewards_look(AchRead read) {
    if (asked >= 0) {
        const int code = spawner_gift_answer();
        if (code == SPAWN_NONE) return;
        answered(code);
    }
    bool known;
    if (chest && had(read, chest, &known)) chest = NULL;
    for (int i = 0; i < ach_count; i++) {
        if (!ach_reached(i)) continue;
        const char *const *item = ach_reward(i);
        for (int k = 0; item[k]; k++) {
            if (given[i] >> k & 1 || had(read, item[k], &known) || !known) continue;
            if (chest && !strncmp(item[k], "Weapon_", 7)) continue;   // one chest at a time
            if (spawner_gift(item[k])) asked = i, asked_item = k;
            return;
        }
        if (!news[i]) continue;
        AchState s;
        ach_state(i, &s);
        if (s.found) from_before += __builtin_popcount(news[i]);
        else if (!ach_note_push_items(ACH_NOTE_REWARD, i, news[i])) return;
        news[i] = 0;
    }
    if (from_before && ach_note_push(ACH_NOTE_REWARDS, from_before)) from_before = 0;
}
