// The inventory's bows, shields, weapons, materials and food for our own screens (ui/item_screen.cpp): what the pouches
// hold (item_pouch.c, read by the game's main thread) and what the game's files say about it (item_data.c).
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ITEM_ACTOR 64
#define ITEM_MAX 512      // more than the game's longest pouch (255 materials)

enum { ITEM_BOW, ITEM_SHIELD, ITEM_WEAPON, ITEM_MATERIAL, ITEM_FOOD, ITEM_ZONAI, ITEM_KEY, ITEM_TABS, ITEM_SYSTEM = ITEM_TABS };   // the inventory's tabs 1 to 8, in order; the last has no items

typedef struct {
    char actor[ITEM_ACTOR];
    char part[ITEM_ACTOR];     // what is fused to it, "" nothing
    char name[96];             // the game's name for the two together, "" when nothing is fused
    int slot;                  // its place in the game's grid: that in the pouch, after the row of abilities
    int ability;               // 1 one of Link's abilities: nothing can be done with it here
    int count;                 // how many, 1 where the pouch keeps no number
    int life;                  // weapons, bows and shields: uses left, -1 unknown
    int life_more;             // uses its bonus added to the most it can have
    uint32_t bonus;            // the bonus of a weapon or the effect of a dish: the hash of the game's word for it, 0 none
    int bonus_value;           // what it adds; a dish's effect level
    int hearts, seconds, price;   // a dish: quarters of a heart, how long the effect lasts, what it sells for; -1 none
} Item;

typedef struct {
    int tab;                   // ITEM_*
    int count, equipped;       // equipped: index into item, -1 none
    Item item[ITEM_MAX];
} ItemPouch;

void item_pouch_want(int tab);                       // ITEM_*, from any thread: keep reading this one; -1 stop
void item_pouch_preload(void);                       // queue all tabs for background reading right after a save loads
int item_pouch_snapshot(int tab, ItemPouch *out);    // 1 when that tab has been read (cached per tab for instant switches)

struct Cpu;
typedef struct {               // the game's calls, armor_sets.c has them
    uint64_t get_struct, get_int, get_enum, element, get_string;
    uint64_t mgr, pouches;     // pouches: the table of pouch handles
    uint64_t fused_name;       // (out, &weapon, &part): how a weapon or shield with a part on it is named, with tags for the words
    uint64_t fill_text;        // (a text box, &{buffer, room}, &number, &flag, text): puts the words in the place of those tags
} ItemPouchGame;
int item_pouch_due(void);
void item_pouch_read(struct Cpu *c, const ItemPouchGame *g);

// What the game's files say about an item, a mod's copy first (item_data.c).
typedef struct {
    char name[96];             // in the game's language
    int power;                 // attack of a weapon or bow, guard of a shield, -1 none
    int life;                  // uses when new, -1 unknown
    float fuse_times;          // how much of a fused part's power it takes
    int fuse_power;            // what it adds when fused to a weapon, and a weapon's own part of the number the game shows
    int hearts;                // quarters of a heart when eaten as it is, 0 none
    char effect[48];           // the effect it has when eaten, "" none
    int effect_level, price;   // price: what it sells for, -1 not for sale
    int has_model;             // 1 when Pack/Actor/<actor>.pack.zs carries a real 3D ModelInfo
} ItemData;
int item_data(const char *actor, ItemData *out);     // 1 found in the game's files
const char *item_word(uint32_t hash);                // the game's word for a bonus or an effect (AttackUp), "" none
uint32_t item_hash(const char *word);                // the game's hash of a word (Murmur3)
const char *item_text(const char *label);            // a text of the inventory's own layout ("1001": Equip), "" none

#ifdef __cplusplus
}
#endif
