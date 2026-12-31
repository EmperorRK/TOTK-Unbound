// The item pouches of the save data as the inventory shows them (item_pouch.h). GameData keeps each kind of item as a
// struct whose member Content is an array with one entry per place, in the order the inventory shows (the game's sort
// rewrites the array). The handles of the pouches are a table of 16 bytes each in the pouch manager; armor_sets.c, which
// owns the site in the game's main loop, passes the calls and the table in. The fields' hashes are Murmur3 of their
// names, and the structs are in the game's GameData/GameDataList.
#include "item_pouch.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "gamefile.h"
#include "game_flags.h"
#include "host.h"
#include "platform/platform.h"

enum : uint32_t {
    CONTENT = 0x4290322e, NAME = 0x25efa387, EQUIP_INDEX = 0x90b81999, LIFE = 0x0355c603, EXTRA_LIFE = 0x054dedbe,
    COMBINED = 0x42a18401, EFFECT = 0xecff4f2a, TYPE = 0x746585e5, VALUE = 0x446d8c20, LEVEL = 0x195a67f5, TIME = 0xaa1f82b8,
    STOCK = 0x22344481, LIFE_RECOVER = 0x515632a9, PRICE = 0x439cc54e, NONE = 0xb6eede09,
};
// The pouches' places in the table (0 weapons, 1 bows, 2 arrows, 3 shields, 4 armor, 5 materials, 6 food, 7 Zonai devices, 8 key items).
static const int pouch_of[ITEM_TABS] = {1, 3, 0, 5, 6, 7, 8};

#define AGAIN_NS 250000000ull   // eating, dropping and sorting show after at most this
static _Atomic int wanted = -1, warm_mask;
static _Atomic uint64_t next;
static PlatMutex lock = PLAT_MUTEX_INIT;
static ItemPouch cached[ITEM_TABS];
static int have_tab[ITEM_TABS];

void item_pouch_want(int tab) {
    if (atomic_exchange(&wanted, tab) != tab) atomic_store(&next, 0);
}
void item_pouch_preload(void) { atomic_store(&warm_mask, (1 << ITEM_TABS) - 1); }
int item_pouch_snapshot(int tab, ItemPouch *out) {
    if (tab < 0 || tab >= ITEM_TABS) return 0;
    plat_mutex_lock(&lock);
    const int ready = have_tab[tab];
    if (ready && out) *out = cached[tab];
    plat_mutex_unlock(&lock);
    return ready;
}
int item_pouch_due(void) {
    return (atomic_load(&wanted) >= 0 && plat_now_ns() >= atomic_load(&next)) || atomic_load(&warm_mask) != 0;
}

static _Alignas(16) uint8_t scratch[0x100];   // guest addresses are host addresses
#define S(at) ((uint64_t)(uintptr_t)scratch + (at))
enum { H_ENTRY = 0x00, H_SUB = 0x20, OUT = 0x40 };

static int ok(Cpu *c, uint64_t f, const ItemPouchGame *g, uint64_t out, uint64_t handle, uint32_t field) {
    return (int)(rt_call(c, f, 4, g->mgr, out, handle, (uint64_t)field) & 1);
}
static int integer(Cpu *c, const ItemPouchGame *g, uint64_t handle, uint32_t field, int none) {
    ST32(S(OUT), (uint32_t)none);
    return ok(c, g->get_int, g, S(OUT), handle, field) ? (int)LD32(S(OUT)) : none;
}
static void string(Cpu *c, const ItemPouchGame *g, uint64_t handle, char out[ITEM_ACTOR]) {
    ST64(S(OUT), 0);
    out[0] = 0;
    if (!ok(c, g->get_string, g, S(OUT), handle, NAME)) return;
    const char *s = (const char *)(uintptr_t)LD64(S(OUT));
    if (s) snprintf(out, ITEM_ACTOR, "%s", s);
}
static int sub(Cpu *c, const ItemPouchGame *g, uint32_t field) {
    memset(scratch + H_SUB, 0, 0x10);
    return ok(c, g->get_struct, g, S(H_SUB), S(H_ENTRY), field);
}

// The game's own name for a weapon or shield with something fused to it, which every language builds in its own way
// ("Black Lizalfos Reaper"). Each pair is asked for once.
static void fused_name(Cpu *c, const ItemPouchGame *g, Item *it) {
    static struct { char actor[ITEM_ACTOR], part[ITEM_ACTOR], name[96]; } kept[128];
    static int n;
    for (int i = 0; i < 128 && i < n; i++)
        if (!strcmp(kept[i].actor, it->actor) && !strcmp(kept[i].part, it->part)) {
            memcpy(it->name, kept[i].name, sizeof it->name);
            return;
        }
    static _Alignas(16) uint8_t out[0x400], words[2][ITEM_ACTOR];   // out: the text's address, then its length
    static _Alignas(16) uint64_t text[2];
    memset(out, 0, sizeof out);
    memcpy(words[0], it->actor, ITEM_ACTOR), memcpy(words[1], it->part, ITEM_ACTOR);
    text[0] = (uint64_t)(uintptr_t)words[0], text[1] = (uint64_t)(uintptr_t)words[1];
    const int found = (int)(rt_call(c, g->fused_name, 3, (uint64_t)(uintptr_t)out, (uint64_t)(uintptr_t)&text[0], (uint64_t)(uintptr_t)&text[1]) & 1);
    const uint64_t at = LD64((uint64_t)(uintptr_t)out);
    const int length = (int)LD32((uint64_t)(uintptr_t)out + 8);
    int plain = found && at >= 0x10000 && length > 0 && length < 256 && mem_guest_readable(at, (uint64_t)length * 2);
    for (int i = 0; plain && i + 1 < length; i++) {   // a tag of group 1 would need the text box we do not have
        const uint16_t *u = (const uint16_t *)(uintptr_t)at + i;
        if (u[0] == 0x0e) plain = u[1] != 1, i += i + 3 < length ? 3 + u[3] / 2 : 3;
    }
    if (plain) {
        static _Alignas(16) uint16_t words_in[256];
        static _Alignas(16) struct { uint64_t at; uint32_t room, pad; } to;
        static _Alignas(16) uint32_t number[4], flag[4];
        static const _Alignas(16) uint8_t box[0x200];   // in the place of the text box: all its switches are off
        memset(words_in, 0, sizeof words_in);
        to.at = (uint64_t)(uintptr_t)words_in, to.room = 256;
        rt_call(c, g->fill_text, 5, (uint64_t)(uintptr_t)box, (uint64_t)(uintptr_t)&to, (uint64_t)(uintptr_t)number, (uint64_t)(uintptr_t)flag, (uint64_t)(uintptr_t)out);
        words_in[255] = 0;
        uint8_t one[8 + sizeof words_in] = {1, 0, 0, 0, 8};   // as a message file with this one text, for the tags still in it
        memcpy(one + 8, words_in, sizeof words_in);
        msbt_text(one, sizeof one, 0, it->name, sizeof it->name);
    }
    rt_log("item pouch: %s + %s is called \"%s\"%s", it->actor, it->part, it->name, plain ? "" : " (no name)");
    memcpy(kept[n % 128].actor, it->actor, ITEM_ACTOR), memcpy(kept[n % 128].part, it->part, ITEM_ACTOR);
    memcpy(kept[n++ % 128].name, it->name, sizeof it->name);
}

void item_pouch_read(Cpu *c, const ItemPouchGame *g) {
    static ItemPouch now;
    const int w = atomic_load(&wanted);
    int tab = -1, from_want = 0;
    if (w >= 0 && w < ITEM_TABS && plat_now_ns() >= atomic_load(&next)) tab = w, from_want = 1;
    else {
        const int mask = atomic_load(&warm_mask);
        for (int i = 0; i < ITEM_TABS && tab < 0; i++)
            if (mask & (1 << i)) tab = i;
    }
    if (tab < 0) return;
    atomic_fetch_and(&warm_mask, ~(1 << tab));
    const uint64_t t0 = plat_now_ns(), pouch = g->pouches + 16ull * (uint64_t)pouch_of[tab];
    const int gear = tab <= ITEM_WEAPON;
    now.tab = tab, now.count = 0, now.equipped = -1;
    const int equipped = gear ? integer(c, g, pouch, EQUIP_INDEX, -1) : -1;
    int places = 0, before = 0;
    if (tab == ITEM_KEY) {   // the game's first row is that of the abilities, which are in no pouch
        static const char *const ability[] = {"Obj_UltraHand", "Obj_OneTouchBond", "Obj_Tooreroof", "Obj_ReverseRecorder", "Obj_AutoBuilder"};
        // The game reserves the entire first row, including locked abilities. Only our displayed list is compact.
        before = (int)(sizeof ability / sizeof *ability);
        for (int i = 0; i < before; i++) {
            char flag[ITEM_ACTOR + 8];
            snprintf(flag, sizeof flag, "IsGet.%s", ability[i]);
            if (game_flag_read_bool(g->mgr, game_flag_hash(flag)) != 1) continue;
            Item *it = &now.item[now.count++];
            *it = (Item){.slot = i, .count = 1, .life = -1, .hearts = -1, .seconds = -1, .price = -1, .ability = 1};
            snprintf(it->actor, sizeof it->actor, "%s", ability[i]);
        }
    }
    for (; places < ITEM_MAX && now.count < ITEM_MAX; places++) {
        memset(scratch + H_ENTRY, 0, 0x10);
        if (!(rt_call(c, g->element, 5, g->mgr, S(H_ENTRY), pouch, (uint64_t)CONTENT, (uint64_t)places) & 1)) break;
        Item *it = &now.item[now.count];
        *it = (Item){.slot = before + places, .count = 1, .life = -1, .hearts = -1, .seconds = -1, .price = -1};
        string(c, g, S(H_ENTRY), it->actor);
        if (!it->actor[0]) continue;
        if (gear) it->life = integer(c, g, S(H_ENTRY), LIFE, -1);
        else it->count = integer(c, g, S(H_ENTRY), STOCK, 1);
        if (tab == ITEM_WEAPON || tab == ITEM_SHIELD) {
            it->life_more = integer(c, g, S(H_ENTRY), EXTRA_LIFE, 0);
            if (it->life_more < 0) it->life_more = 0;
            if (sub(c, g, COMBINED)) string(c, g, S(H_SUB), it->part);
            if (it->part[0]) fused_name(c, g, it);
        }
        if (tab == ITEM_FOOD) it->hearts = integer(c, g, S(H_ENTRY), LIFE_RECOVER, -1), it->price = integer(c, g, S(H_ENTRY), PRICE, -1);
        if (tab != ITEM_MATERIAL && tab < ITEM_ZONAI && sub(c, g, EFFECT)) {
            ST32(S(OUT), NONE);
            if (ok(c, g->get_enum, g, S(OUT), S(H_SUB), TYPE)) it->bonus = LD32(S(OUT));
            if (it->bonus == NONE) it->bonus = 0;
            if (it->bonus) it->bonus_value = integer(c, g, S(H_SUB), gear ? VALUE : LEVEL, 0);
            if (it->bonus && !gear) it->seconds = integer(c, g, S(H_SUB), TIME, -1);
        }
        if (places == equipped) now.equipped = now.count;
        now.count++;
    }
    plat_mutex_lock(&lock);
    const int changed = !have_tab[tab] || cached[tab].count != now.count;
    cached[tab] = now, have_tab[tab] = 1;
    plat_mutex_unlock(&lock);
    if (changed) rt_log("item pouch: tab %d, %d items in %d places, %d in use, read in %.2f ms", tab, now.count, places, equipped, (plat_now_ns() - t0) / 1e6);
    static int told;
    if (!(told & 1 << tab)) {
        told |= 1 << tab;
        for (int i = 0; i < now.count && i < (tab >= ITEM_ZONAI ? 60 : 5); i++) {
            const Item *it = &now.item[i];
            rt_log("item pouch:  %s + %s x%d, uses %d (+%d), %s %d, hearts %d, %d s, price %d", it->actor, it->part[0] ? it->part : "nothing",
                   it->count, it->life, it->life_more, it->bonus ? item_word(it->bonus) : "no bonus", it->bonus_value, it->hearts, it->seconds, it->price);
        }
    }
    if (from_want) atomic_store(&next, plat_now_ns() + AGAIN_NS);
}
