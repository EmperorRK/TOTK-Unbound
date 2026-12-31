// Armor that comes apart: ZGW's pieces name groups of materials (ArmorParam HiddenMaterialGroupList) that go when another
// piece Link wears asks for it (HideMaterialGroupNameList), as a tunic's skirt under trousers with one of their own.
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#include "ui_text.h"   // C linkage for its functions, too

#define ARMOR_SPLIT_WORDS 2
typedef struct {
    const char *name;                // the group's name without G_ZGW_
    UiTextId gone[4], stays[4];      // the parts that go and the ones that stay, 0 ends a list
} ArmorSplit;

const ArmorSplit *armor_split(int i);   // NULL past the last one
void armor_split_add(uint64_t bits[ARMOR_SPLIT_WORDS], const char *group);   // sets the bit of a group known here

#ifdef __cplusplus
}
#endif
