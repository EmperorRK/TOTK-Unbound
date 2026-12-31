// What our item screens show about an item (item_pouch.h ItemData), read from the game's files as the game reads them, a
// mod's copy first, so a mod that changes a weapon shows its own values. Nothing here touches the game's memory.
//
// The power the inventory shows is in the game's lists of all items, which a mod can change without the actor's own tables:
// - RSDB/PouchActorInfo: EquipmentPerformance, a weapon's or shield's own power, and WeaponType. The game shows a two-handed
//   weapon with 0.95 of it, rounded down, and a spear with 1.326856 of it, rounded up (main+0x1794730 on 1.2.1, the same
//   factors on 1.4.3): a Fierce Deity Sword hits with 40, shows 38
// - RSDB/AttachmentActorInfo: AttachmentAdditionalDamage, the power it gives as a fused part
// Pack/Actor/<actor>.pack.zs holds a table per component, and with it the tables it builds on ($parent):
// - Component/WeaponParam, BowParam: BaseAttack; ShieldParam: GuardPower, for what the list does not have; AttachMulAttackValue and AttachMulGuardValue,
//   how much of a fused part's power counts (absent: all of it once)
// - Component/AttachmentParam: AdditionalDamage, a fused part's power for what the list does not have, 1 where the table
//   does not say. A melee weapon of the game has the number the inventory shows for it here too
// - Life/LifeParameters: MaxLife
// - GameParameter/CureParam: HitPointRecover (quarters of a heart), EffectType, EffectLevel
// - GameParameter/PriceParam: SellingPrice
// Names are in Mals/<locale>.Product.<n>.sarc.zs, ActorMsg/PouchContent.msbt (<actor>_Name), the words of the
// inventory's own layout in LayoutMsg/Pouch_00.msbt, those of its strip of keys in PauseMenuOverlay_00.msbt ("guide 1003").
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fs.h"
#include "gamefile.h"
#include "host.h"
#include "item_pouch.h"
#include "mods.h"
#include "platform/platform.h"

int sarc_member(const uint8_t *p, size_t n, const char *name, size_t *at, size_t *size);   // camera_speed.c

uint32_t item_hash(const char *word) {
    const size_t n = strlen(word);
    uint32_t h = 0, k = 0;
#define TURN(x, by) ((x) << (by) | (x) >> (32 - (by)))
    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        k = u32le((const uint8_t *)word + i) * 0xcc9e2d51u, k = TURN(k, 15) * 0x1b873593u;
        h ^= k, h = TURN(h, 13) * 5 + 0xe6546b64u;
    }
    k = 0;
    for (size_t j = n; j-- > i;) k = k << 8 | (uint8_t)word[j];
    if (n & 3) k *= 0xcc9e2d51u, h ^= TURN(k, 15) * 0x1b873593u;
#undef TURN
    h ^= (uint32_t)n, h ^= h >> 16, h *= 0x85ebca6bu, h ^= h >> 13, h *= 0xc2b2ae35u;
    return h ^ h >> 16;
}

// The values the pouches' bonus and effect fields can have (the game's GameDataList names them).
static const char *const words[] = {
    "AttackUp", "AttackUpPlus", "DurabilityUp", "DurabilityUpPlus", "FinishBlow", "LongThrow", "RapidFire", "ThreeWayZoom",
    "FiveWay", "GuardUp", "GuardUpPlus",
    "ResistHot", "ResistBurn", "ResistCold", "ResistElectric", "ResitLightning", "ResistFreeze", "ResistAncient", "SwimSpeedUp",
    "DecreaseSwimStamina", "SpinAttack", "ClimbWaterfall", "ClimbSpeedUp", "ClimbSpeedUpOnlyHorizontaly", "AttackUpCold",
    "AttackUpHot", "AttackUpThunderstorm", "AttackUpDark", "AttackUpBone", "QuietnessUp", "SandMoveUp", "SnowMoveUp", "WakeWind",
    "TwiceJump", "EmergencyAvoid", "DefenseUp", "AllSpeed", "MiasmaGuard", "LifeRecover", "LifeMaxUp", "StaminaRecover",
    "ExStaminaMaxUp", "LifeRepair", "DivingMobilityUp", "NotSlippy", "Moisturizing", "LightEmission", "RupeeGuard", "FallResist",
    "SwordBeamUp", "VisualizeLife", "NightMoveSpeedUp", "NightGlow", "NoBurning", "NoFallDamage", "NoSlip", "DecreaseZonauEnergy",
    "ZonauEnergyHealUp", "MiasmaDefenseUp"};
const char *item_word(uint32_t hash) {
    static uint32_t of[sizeof words / sizeof *words];   // every caller fills it with the same values
    for (size_t i = 0; i < sizeof words / sizeof *words; i++) {
        if (!of[i]) of[i] = item_hash(words[i]);
        if (of[i] == hash) return words[i];
    }
    return "";
}

// ---- the texts

typedef struct { char label[ITEM_ACTOR]; char text[96]; } Text;
typedef struct { Text *all; int count, room; } Texts;
static Texts names, layout;   // under lock, and not changed again once read
static int texts_read;
static PlatMutex lock = PLAT_MUTEX_INIT;

static void add(Texts *t, const char *label, size_t len, const uint8_t *txt, size_t txt_n, uint32_t index) {
    if (len >= ITEM_ACTOR) return;
    if (t->count == t->room) {
        Text *grown = realloc(t->all, (size_t)(t->room * 2 + 256) * sizeof *grown);
        if (!grown) return;
        t->all = grown, t->room = t->room * 2 + 256;
    }
    Text *e = &t->all[t->count++];
    memcpy(e->label, label, len), e->label[len] = 0;
    msbt_text(txt, txt_n, index, e->text, sizeof e->text);
}
static void name_label(const char *label, size_t len, const uint8_t *txt, size_t txt_n, uint32_t index, void *ctx) {
    if (len > 5 && !memcmp(label + len - 5, "_Name", 5)) add(ctx, label, len - 5, txt, txt_n, index);
}
static void layout_label(const char *label, size_t len, const uint8_t *txt, size_t txt_n, uint32_t index, void *ctx) {
    add(ctx, label, len, txt, txt_n, index);
}
static void guide_label(const char *label, size_t len, const uint8_t *txt, size_t txt_n, uint32_t index, void *ctx) {
    char to[ITEM_ACTOR] = "guide ";
    if (len + 6 >= sizeof to) return;
    memcpy(to + 6, label, len);
    add(ctx, to, len + 6, txt, txt_n, index);
}
static int by_label(const void *a, const void *b) { return strcmp(((const Text *)a)->label, ((const Text *)b)->label); }

static void read_texts(void) {
    texts_read = 1;
    char prefix[32];
    snprintf(prefix, sizeof prefix, "Mals/%s.Product.", mods_mals_locale());
    const char *rel = romfs_find(prefix, ".sarc.zs");
    size_t n = 0, at, size;
    uint8_t *sarc = rel ? romfs_read_plain(rel, &n) : NULL;
    if (sarc && sarc_member(sarc, n, "ActorMsg/PouchContent.msbt", &at, &size)) msbt_each(sarc + at, size, name_label, &names);
    if (sarc && sarc_member(sarc, n, "ActorMsg/Attachment.msbt", &at, &size)) msbt_each(sarc + at, size, name_label, &names);   // what is no item but can be fused
    if (sarc && sarc_member(sarc, n, "LayoutMsg/Pouch_00.msbt", &at, &size)) msbt_each(sarc + at, size, layout_label, &layout);
    if (sarc && sarc_member(sarc, n, "LayoutMsg/PauseMenuOverlay_00.msbt", &at, &size)) msbt_each(sarc + at, size, guide_label, &layout);
    free(sarc);
    if (names.count) qsort(names.all, (size_t)names.count, sizeof *names.all, by_label);
    if (layout.count) qsort(layout.all, (size_t)layout.count, sizeof *layout.all, by_label);
    rt_log("item data: %d names and %d inventory texts from %s", names.count, layout.count, rel ? rel : prefix);
}
static const char *text_of(const Texts *t, const char *label) {
    int low = 0, high = t->count;
    while (low < high) {
        const int mid = (low + high) / 2, way = strcmp(t->all[mid].label, label);
        if (!way) return t->all[mid].text;
        if (way < 0) low = mid + 1;
        else high = mid;
    }
    return "";
}
const char *item_text(const char *label) {
    if (!romfs_file_count()) return "";
    plat_mutex_lock(&lock);
    if (!texts_read) read_texts();
    const char *s = text_of(&layout, label);
    plat_mutex_unlock(&lock);
    return s;
}

// ---- an actor's tables

// Name i of the archive and its file; 0 past the last one.
static int member(const uint8_t *p, size_t n, uint32_t i, const char **name, size_t *at, size_t *size) {
    if (n < 0x20 || memcmp(p, "SARC", 4) || u32le(p + 12) > n) return 0;
    const uint32_t files = p[0x1a] | p[0x1b] << 8, data = u32le(p + 12), texts = 0x20 + files * 16 + 8;
    if (i >= files || texts > data) return 0;
    const uint8_t *e = p + 0x20 + i * 16;
    const uint32_t text = texts + (u32le(e + 4) & 0xffffff) * 4, from = u32le(e + 8), to = u32le(e + 12);
    if (text >= data || !memchr(p + text, 0, data - text) || from > to || to > n - data) return 0;
    *name = (const char *)p + text, *at = data + from, *size = to - from;
    return 1;
}

// The stem of a table's name: Component/WeaponParam/Weapon_Sword_070.game__... -> Weapon_Sword_070
static int stem(const char *path, char out[ITEM_ACTOR]) {
    const char *slash = strrchr(path, '/'), *from = slash ? slash + 1 : path, *dot = strchr(from, '.');
    const size_t n = dot ? (size_t)(dot - from) : 0;
    out[0] = 0;
    if (!n || n >= ITEM_ACTOR) return 0;
    memcpy(out, from, n), out[n] = 0;
    return 1;
}

enum { CHAIN = 8 };
typedef struct { Byml table[CHAIN]; int count; } Chain;

static int find_table(const uint8_t *pack, size_t n, const char *folder, const char *want, Byml *out) {
    const char *name;
    size_t at, size, len = strlen(folder);
    char is[ITEM_ACTOR];
    for (uint32_t i = 0; member(pack, n, i, &name, &at, &size); i++)
        if (!strncmp(name, folder, len) && stem(name + len, is) && !strcmp(is, want)) return byml_open(out, pack + at, size);
    return 0;
}

// The tables of one component, the actor's own first. Its table can carry another actor's name; then it is the one no
// other table of the folder builds on, the longest name where several are left (Item_Plant_B, not Item_Plant).
static void chain(const uint8_t *pack, size_t n, const char *folder, const char *actor, Chain *out) {
    out->count = 0;
    char cur[ITEM_ACTOR];
    snprintf(cur, sizeof cur, "%s", actor);
    Byml b;
    if (!find_table(pack, n, folder, cur, &b)) {
        const char *name, *other;
        size_t at, size, len = strlen(folder);
        char best[ITEM_ACTOR] = "";
        for (uint32_t i = 0; member(pack, n, i, &name, &at, &size); i++) {
            char mine[ITEM_ACTOR], base[ITEM_ACTOR];
            if (strncmp(name, folder, len) || !stem(name + len, mine)) continue;
            int used = 0;
            for (uint32_t j = 0; !used && member(pack, n, j, &other, &at, &size); j++)
                if (!strncmp(other, folder, len) && byml_open(&b, pack + at, size)) {
                    const char *parent = byml_str(&b, b.root, "$parent");
                    used = parent && stem(parent, base) && !strcmp(base, mine);
                }
            if (!used && strlen(mine) > strlen(best)) snprintf(best, sizeof best, "%s", mine);
        }
        snprintf(cur, sizeof cur, "%s", best);
    }
    while (cur[0] && out->count < CHAIN && find_table(pack, n, folder, cur, &b)) {
        out->table[out->count++] = b;
        const char *parent = byml_str(&b, b.root, "$parent");
        if (!parent || !stem(parent, cur)) break;
    }
}
static int number(const Chain *c, const char *key, int none) {
    uint8_t t;
    uint32_t v;
    for (int i = 0; i < c->count; i++)
        if (byml_get(&c->table[i], c->table[i].root, key, &t, &v) && (t == BY_INT || t == BY_UINT)) return (int)v;
    return none;
}
static float real(const Chain *c, const char *key, float none) {
    uint8_t t;
    uint32_t v;
    for (int i = 0; i < c->count; i++)
        if (byml_get(&c->table[i], c->table[i].root, key, &t, &v) && t == 0xd2) {
            float f;
            memcpy(&f, &v, 4);
            return f;
        }
    return none;
}

static int has_real_model(const uint8_t *pack, size_t n) {
    const char *name;
    size_t at, size;
    for (uint32_t i = 0; member(pack, n, i, &name, &at, &size); i++)
        if (!strncmp(name, "Component/ModelInfo/", 20) && strncmp(name + 20, "Dummy.", 6)) return 1;
    return 0;
}

// ---- the game's lists

typedef struct { const char *prefix; Byml b; int read, open; } List;   // under lock; kept for the run
static List pouch_list = {.prefix = "RSDB/PouchActorInfo.Product."}, part_list = {.prefix = "RSDB/AttachmentActorInfo.Product."};

static uint32_t list_row(List *l, const char *actor) {
    if (!l->read) {
        l->read = 1;
        const char *rel = romfs_find(l->prefix, ".rstbl.byml.zs");
        size_t n = 0;
        uint8_t *file = rel ? romfs_read_plain(rel, &n) : NULL;
        l->open = file && byml_open(&l->b, file, n);
        if (!l->open) free(file), rt_log("item data: %s could not be read, the actors' own tables stand in", l->prefix);
    }
    return l->open ? byml_row(&l->b, actor) : 0;
}
static int list_number(List *l, const char *actor, const char *key, int none) {
    uint8_t t;
    uint32_t v;
    const uint32_t row = list_row(l, actor);
    return row && byml_get(&l->b, row, key, &t, &v) && (t == BY_INT || t == BY_UINT) ? (int)v : none;
}

// The number the inventory shows for a weapon of that power, with the game's own factors.
static int shown_power(int power, const char *type) {
    if (type && !strcmp(type, "LargeSword")) return (int)floorf((float)power * 0.95f);
    if (type && !strcmp(type, "Spear")) return (int)ceilf((float)power * 1.326856f);
    return power;
}

static int read_item(const char *actor, ItemData *d) {
    char rel[128];
    snprintf(rel, sizeof rel, "Pack/Actor/%s.pack.zs", actor);
    size_t n = 0;
    uint8_t *pack = romfs_read_plain(rel, &n);
    if (!pack) return 0;
    // Light of Blessing and Sage's Will only carry a bare yellow sphere, Korok Seed carries a dummy Palm Fruit,
    // and actors whose only ModelInfo is Dummy (e.g. Obj_AutoBuilder) carry a red placeholder figure.
    d->has_model = strcmp(actor, "Obj_DungeonClearSeal") && strcmp(actor, "Obj_SageWill") && strcmp(actor, "Obj_KorokNuts") &&
                   has_real_model(pack, n);
    Chain c;
    const int bow = !strncmp(actor, "Weapon_Bow_", 11), shield = !strncmp(actor, "Weapon_Shield_", 14);
    if (!strncmp(actor, "Weapon_", 7)) {
        chain(pack, n, bow ? "Component/BowParam/" : shield ? "Component/ShieldParam/" : "Component/WeaponParam/", actor, &c);
        d->power = number(&c, shield ? "GuardPower" : "BaseAttack", -1);
        d->fuse_times = real(&c, shield ? "AttachMulGuardValue" : "AttachMulAttackValue", 1);
        chain(pack, n, "Life/LifeParameters/", actor, &c);
        d->life = number(&c, "MaxLife", -1);
    }
    chain(pack, n, "Component/AttachmentParam/", actor, &c);
    d->fuse_power = number(&c, "AdditionalDamage", c.count ? 1 : 0);
    if (!strncmp(actor, "Weapon_", 7)) {
        const int power = list_number(&pouch_list, actor, "EquipmentPerformance", -1);
        if (power >= 0) d->power = shown_power(power, byml_str(&pouch_list.b, list_row(&pouch_list, actor), "WeaponType"));
        else if (!bow && !shield && d->power >= 0 && d->fuse_power > 0) d->power = d->fuse_power;
    }
    d->fuse_power = list_number(&part_list, actor, "AttachmentAdditionalDamage", d->fuse_power);
    chain(pack, n, "GameParameter/CureParam/", actor, &c);
    d->hearts = number(&c, "HitPointRecover", 0), d->effect_level = number(&c, "EffectLevel", 0);
    for (int i = 0; i < c.count; i++) {
        const char *word = byml_str(&c.table[i], c.table[i].root, "EffectType");
        if (!word) continue;
        if (strcmp(word, "None")) snprintf(d->effect, sizeof d->effect, "%s", word);
        break;
    }
    chain(pack, n, "GameParameter/PriceParam/", actor, &c);
    d->price = number(&c, "SellingPrice", -1);
    free(pack);
    return 1;
}

typedef struct { char actor[ITEM_ACTOR]; ItemData data; int found; } Known;
static Known *known;
static int nknown, room;

int item_data(const char *actor, ItemData *out) {
    *out = (ItemData){.power = -1, .life = -1, .fuse_times = 1, .price = -1};
    if (!actor[0]) return 0;
    snprintf(out->name, sizeof out->name, "%s", actor);
    if (!romfs_file_count()) return 0;   // asked before the file system is up: nothing is kept
    plat_mutex_lock(&lock);
    if (!texts_read) read_texts();
    int found = -1;
    for (int i = 0; i < nknown && found < 0; i++)
        if (!strcmp(known[i].actor, actor)) *out = known[i].data, found = known[i].found;
    if (found < 0) {
        found = read_item(actor, out);
        const char *name = text_of(&names, actor);
        if (name[0]) snprintf(out->name, sizeof out->name, "%s", name);
        if (nknown == room) {
            Known *grown = realloc(known, (size_t)(room * 2 + 64) * sizeof *grown);
            if (grown) known = grown, room = room * 2 + 64;
        }
        if (nknown < room) snprintf(known[nknown].actor, ITEM_ACTOR, "%s", actor), known[nknown].data = *out, known[nknown++].found = found;
    }
    plat_mutex_unlock(&lock);
    return found;
}
