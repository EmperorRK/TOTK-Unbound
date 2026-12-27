// The parts of ZGW's armor that another piece hides (armor_splits.h). What hides what is read from the player's own
// files (armor_data.c); this table only has the words for the parts, seen on the meshes of ZGW 1.0.8's models.
#include "armor_splits.h"

#include <string.h>

#define PREFIX "G_ZGW_"
#define S(part) UI_MENU_SPLIT_##part

static const ArmorSplit splits[] = {
    {"Armor_001_U", {S(SKIRT), S(SASH), S(BELT)}, {S(UPPER), S(CHEST), S(SHOULDERS), S(SLEEVES)}},
    {"Armor_005_U", {S(SKIRT), S(BELT)}, {S(VEST), S(SHIRT)}},
    {"Armor_006_U", {S(CORSET), S(SKIRT), S(WAIST)}, {S(CHEST), S(SHOULDERS), S(COLLAR), S(GLOVES)}},
    {"Armor_008_U", {S(SKIRT), S(WAIST), S(BELT)}, {S(STRAPS), S(SHOULDERS), S(COLLAR)}},
    {"Armor_009_U", {S(CORSET), S(SKIRT), S(SASH), S(HEM)}, {S(UPPER), S(FUR), S(SHOULDERS), S(GLOVES)}},
    {"Armor_011_U", {S(RIM)}, {S(CHEST), S(SHOULDERS), S(SLEEVES), S(GLOVES)}},
    {"Armor_012_U", {S(LOWER_SUIT)}, {S(UPPER), S(FISHNET), S(SLEEVES), S(GLOVES)}},
    {"Armor_014_U", {S(BELT), S(ROPE), S(POUCHES)}, {S(VEST), S(ROPE), S(GLOVES)}},
    {"Armor_020_U", {S(SKIRT), S(WAIST), S(BELLY)}, {S(CHEST), S(SHOULDERS), S(COLLAR), S(GLOVES)}},
    {"Armor_022_U", {S(BELT)}, {S(WRAPS), S(NECKLACE)}},
    {"Armor_024_U", {S(LOWER), S(CHAINS)}, {S(UPPER), S(NECKLACE), S(ARMBANDS)}},
    {"Armor_026_U", {S(CHAINS)}, {S(SUIT), S(NECKLACE), S(ARMBANDS)}},
    {"Armor_027_U", {S(BELT)}, {S(JEWELRY), S(NECKLACE), S(ARMBANDS)}},
    {"Armor_028_U", {S(STRAPS), S(BEADS)}, {S(NECKLACE), S(JEWELRY)}},
    {"Armor_029_U", {S(LOWER)}, {S(JEWELRY), S(ARMBANDS)}},
    {"Armor_046_U", {S(BELLY), S(BELT), S(WAIST)}, {S(CHEST), S(SLEEVES), S(GLOVES)}},
    {"Armor_055_U", {S(SUIT)}, {S(BACK), S(SHOULDERS), S(POCKETS), S(GLOVES)}},
    {"Armor_1006_U", {S(SKIRT)}, {S(CAPE), S(UPPER), S(SCARF), S(ARMBANDS)}},
    {"Armor_1044_U", {S(SWEATER)}, {S(COLLAR), S(RIBBONS), S(ARMBANDS)}},
    {"Armor_1046_U", {S(LOWER_SUIT)}, {S(UPPER), S(SCARF), S(ARMBANDS)}},
    {"Armor_1051_U", {S(BELT), S(LAMPS)}, {S(CHAINS), S(STRAPS), S(GLOVES)}},
    {"Armor_1061_U", {S(SASH)}, {S(UPPER), S(COLLAR), S(NECKLACE)}},
    {"Armor_1066_U", {S(SKIRT), S(FRONT), S(BEADS)}, {S(SCARF), S(JEWELRY), S(ARMBANDS)}},
    {"Armor_1071_U", {S(DRESS), S(BEADS)}, {S(SLEEVES), S(BRA), S(NECKLACE)}},
    {"Armor_1076_U", {S(SKIRT)}, {S(UPPER), S(SLEEVES), S(GLOVES)}},
    {"Armor_1086_U", {S(ROBE), S(SKIRT), S(RIBBONS)}, {S(UPPER), S(SLEEVES), S(SASH), S(NECKLACE)}},
    {"Armor_1091_U", {S(SKIRT), S(BELT), S(SASH)}, {S(STRAPS), S(COLLAR), S(JEWELRY), S(ARMBANDS)}},
    {"Armor_1096_U", {S(SKIRT)}, {S(UPPER), S(RIBBONS), S(NECKLACE)}},
    {"Armor_1106_U", {S(LOWER), S(BELT), S(ROPE)}, {S(UPPER), S(COLLAR), S(SLEEVES)}},
    {"Armor_1141_U", {S(FRONT), S(WRAPS), S(SASH), S(STRAPS)}, {S(CAPE), S(SLEEVES), S(COLLAR), S(GLOVES)}},
    {"Armor_1150_U", {S(LOWER), S(BELT), S(ROPE)}, {S(UPPER), S(COLLAR), S(SLEEVES)}},
    {"Armor_116_U", {S(SKIRT)}, {S(UPPER), S(SLEEVES)}},
    {"Armor_141_U", {S(HEM), S(BELT)}, {S(UPPER), S(SCARF), S(SLEEVES), S(GLOVES)}},
    {"Armor_160_U", {S(LOWER), S(BELT), S(ROPE)}, {S(UPPER), S(COLLAR), S(SLEEVES)}},
    {"Armor_171_U", {S(BELLY), S(WAIST)}, {S(CHEST), S(SHOULDERS), S(CAPE), S(GLOVES)}},
    {"Armor_172_U", {S(SKIRT), S(SHIRT_HEM)}, {S(VEST), S(BELT), S(BAG), S(CAPE)}},
    {"Armor_175_U", {S(BAG), S(STRAPS), S(RIBBONS)}, {S(SHIRT), S(BRA)}},
    {"Armor_177_U", {S(SUIT)}, {S(COLLAR), S(ARMBANDS)}},
    {"Armor_178_U", {S(SKIRT), S(SASH)}, {S(SHIRT), S(BELT), S(NECKLACE), S(GLOVES)}},
    {"Armor_179_U", {S(SKIRT), S(RIBBONS)}, {S(UPPER), S(ROPE), S(COLLAR), S(ARMBANDS)}},
    {"Armor_180_U", {S(BELT)}, {S(CHEST), S(SHOULDERS), S(CAPE), S(GLOVES)}},
    {"Armor_181_U", {S(WAIST), S(BELT)}, {S(CHEST), S(SHOULDERS), S(SLEEVES), S(COLLAR)}},
    {"Armor_182_U", {S(SKIRT)}, {S(CHEST), S(SHOULDERS), S(SLEEVES), S(GLOVES)}},
    {"Armor_184_U", {S(SKIRT), S(WAIST), S(BELT)}, {S(CHEST), S(SHOULDERS), S(FLAG), S(GLOVES)}},
    {"Armor_200_U", {S(HEM), S(BELT)}, {S(UPPER), S(SLEEVES), S(SCARF)}},
    {"Armor_205_U", {S(WRAPS)}, {S(VEST), S(SHIRT), S(SCARF), S(ARMBANDS)}},
    {"Armor_210_U", {S(DRESS), S(BELT)}, {S(BRA), S(SHOULDERS), S(GLOVES), S(JEWELRY)}},
    {"Armor_215_U", {S(SKIRT), S(BELT)}, {S(UPPER), S(SLEEVES), S(SCARF), S(COLLAR)}},
    {"Armor_225_U", {S(BELLY), S(SKIRT), S(BELT)}, {S(CHEST), S(SHOULDERS), S(COLLAR), S(ARMBANDS)}},
    {"Armor_230_U", {S(SKIRT), S(BELT)}, {S(UPPER), S(SLEEVES), S(STRAPS)}},
    {"Armor_BeeGirl_U", {S(SUIT)}, {S(WINGS), S(FUR)}},
    {"Armor_BunnyBondage_U", {S(BOTTOMS)}, {S(UPPER), S(COLLAR), S(GLOVES), S(ARMBANDS)}},
    {"Armor_Default01_U", {S(LOWER), S(RIBBONS)}, {S(UPPER), S(GLOVES)}},
    {"Armor_GoddessDressOG_U", {S(SKIRT)}, {S(BRA), S(BELT), S(NECKLACE), S(ARMBANDS)}},
    {"Armor_HawaiiFlowers_U", {S(SKIRT), S(RIBBONS)}, {S(FLOWERS)}},
    {"Armor_HotSprings_U", {S(LOWER)}, {S(UPPER)}},
    {"Armor_Kunoichi_U", {S(RIBBONS)}, {S(VEST), S(SASH), S(SHOULDERS), S(ARMBANDS)}},
    {"Armor_LightDragon_U", {S(SKIRT), S(BEADS)}, {S(BRA), S(SHOULDERS), S(COLLAR), S(NECKLACE)}},
    {"Armor_LoruBikini_U", {S(BIKINI)}, {S(PATCHES)}},
    {"Armor_Octorok_U", {S(TENTACLES)}, {0}},
    {"Armor_Oktoberfest_U", {S(SKIRT)}, {S(CORSET), S(NECKLACE), S(ARMBANDS)}},
    {"Armor_PrincessDaphne_U", {S(SKIRT), S(LOWER_SUIT)}, {S(UPPER), S(SLEEVES)}},
    {"Armor_PyraNrm_U", {S(LOWER_SUIT)}, {S(UPPER), S(CHEST), S(SHOULDERS), S(WINGS)}},
    {"Armor_RoyalRiding_U", {S(HEM)}, {S(UPPER), S(SLEEVES), S(COLLAR)}},
    {"Armor_SexyGown_U", {S(SKIRT)}, {S(UPPER), S(JEWELRY)}},
    {"Armor_Succubus_U", {S(RIBBONS)}, {S(BRA), S(WINGS), S(COLLAR), S(GLOVES)}},
    {"Armor_SunDress_U", {S(SKIRT)}, {S(UPPER), S(BAG), S(JEWELRY)}},
    {"Armor_Violynne_U", {S(SHIRT_HEM), S(STRAPS)}, {S(VEST), S(SHIRT), S(VIOLIN), S(GLOVES)}},
    {"Armor_178_H", {S(COAT), S(CAPE)}, {S(HELMET), S(COLLAR)}},
    {"Armor_200_H", {S(CLOAK), S(HOOD)}, {S(WREATH)}},
    {"Armor030_PipeFixed", {S(SHORT_PIPES)}, {S(HELMET), S(LONG_PIPES)}},
    {"Armor030_PipeLoose", {S(LONG_PIPES)}, {S(HELMET), S(SHORT_PIPES)}},
};
_Static_assert(sizeof splits / sizeof *splits <= 64 * ARMOR_SPLIT_WORDS, "a bit per split");

const ArmorSplit *armor_split(int i) { return i >= 0 && i < (int)(sizeof splits / sizeof *splits) ? &splits[i] : NULL; }

void armor_split_add(uint64_t bits[ARMOR_SPLIT_WORDS], const char *group) {
    if (strncmp(group, PREFIX, sizeof PREFIX - 1)) return;
    for (int i = 0; armor_split(i); i++)
        if (!strcmp(splits[i].name, group + sizeof PREFIX - 1)) bits[i / 64] |= 1ull << i % 64;
}
