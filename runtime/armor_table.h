// Which ArmorParam table a piece of armor uses. Most actors have one of their own name, but not all: Armor_011_Upper
// (the Flamebreaker armor without stars) uses Armor_030_Upper's, and its own pack holds no other.
#pragma once
#include <stdio.h>
#include <string.h>

#include "armor_sets.h"
#include "gamefile.h"
#include "sarc.h"

// The file name of a path without its folders and endings: ?Component/ArmorParam/Armor_030_Upper.game__component__
// ArmorParam.bgyml -> Armor_030_Upper. 0 when there is none or it does not fit; out is then as it was.
static int armor_path_name(const char *path, char out[ARMOR_ACTOR]) {
    const char *slash = path ? strrchr(path, '/') : NULL;
    const char *dot = slash ? strchr(slash, '.') : NULL;
    if (!dot || dot == slash + 1 || dot - slash - 1 >= ARMOR_ACTOR) return 0;
    const size_t len = (size_t)(dot - slash - 1);
    memcpy(out, slash + 1, len);
    out[len] = 0;
    return 1;
}

// The ArmorParam table of actor in its unpacked pack: the one the actor's Components name as ArmorRef, else the one of
// its own name. 0 when the pack has neither.
static int armor_table(const uint8_t *pack, size_t n, const char *actor, Byml *out) {
    char member[200], name[ARMOR_ACTOR];
    size_t at, size;
    uint8_t t;
    uint32_t parts;
    Byml b;
    snprintf(member, sizeof member, "Actor/%s.engine__actor__ActorParam.bgyml", actor);
    if (sarc_member(pack, n, member, &at, &size) && byml_open(&b, pack + at, size) &&
        byml_get(&b, b.root, "Components", &t, &parts) && t == BY_DICT && armor_path_name(byml_str(&b, parts, "ArmorRef"), name)) {
        snprintf(member, sizeof member, "Component/ArmorParam/%s.game__component__ArmorParam.bgyml", name);
        if (sarc_member(pack, n, member, &at, &size) && byml_open(out, pack + at, size)) return 1;
    }
    snprintf(member, sizeof member, "Component/ArmorParam/%s.game__component__ArmorParam.bgyml", actor);
    return sarc_member(pack, n, member, &at, &size) && byml_open(out, pack + at, size);
}
