// The list of achievements (achievements.h). The flags are the game's own names, all found in its list of saved values and in a
// 1.2.1 save; the icons are its pictures of these actors, read from the player's files.
#include "achievements.h"

#include <stddef.h>

#include "achievements_hashes.h"

#define COUNT(a) ((int)(sizeof(a) / sizeof *(a)))

// Values of the game's enums, as the hashes of their names
#define CLEAR 0x62965740u      // "Clear"
#define OPEN 0x1818ec02u       // "Open"
#define UNOPENED 0x8d96a2c5u   // "Unopened"

static const char *const kPadUpgrades[] = {
    "IsGet.Obj_Camera", "IsGet.Obj_AutoBuilder", "IsGet.Obj_WarpDLC", NULL,
};
static const char *const kVows[] = {
    "IsGet.Obj_SageSoul_Rito", "IsGet.Obj_SageSoul_Goron", "IsGet.Obj_SageSoul_Zora", "IsGet.Obj_SageSoul_Gerudo",
    "IsGet.Obj_SageSoul_Zonau", NULL,
};
static const char *const kSolemnVows[] = {
    "IsGet.Obj_SageSoulPlus_Rito", "IsGet.Obj_SageSoulPlus_Goron", "IsGet.Obj_SageSoulPlus_Zora",
    "IsGet.Obj_SageSoulPlus_Gerudo", "IsGet.Obj_SageSoulPlus_Zonau", NULL,
};
static const char *const kStables[] = {
    "HorseInn_ArrivedBaseCamp", "HorseInn_ArrivedDegudo", "HorseInn_ArrivedFutago", "HorseInn_ArrivedHeigen",
    "HorseInn_ArrivedHigakare", "HorseInn_ArrivedKougen", "HorseInn_ArrivedLakeSide", "HorseInn_ArrivedMaritta",
    "HorseInn_ArrivedMinakare", "HorseInn_ArrivedMori", "HorseInn_ArrivedRiverSide", "HorseInn_ArrivedSanroku",
    "HorseInn_ArrivedSetsugen", "HorseInn_ArrivedSitsugen", "HorseInn_ArrivedTabanta", NULL,
};
static const char *const kMedals[] = {
    "IsGet.Obj_DefeatHonor_00", "IsGet.Obj_DefeatHonor_01", "IsGet.Obj_DefeatHonor_02", "IsGet.Obj_DefeatHonor_03",
    "IsGet.Obj_DefeatHonor_04", "IsGet.Obj_DefeatHonor_05", NULL,
};
static const char *const kGleeoks[] = {
    "DefeatedEnemyNum.Enemy_Drake_Fire", "DefeatedEnemyNum.Enemy_Drake_Ice", "DefeatedEnemyNum.Enemy_Drake_Electric",
    "DefeatedEnemyNum.Enemy_Drake_Mix", NULL,
};
static const char *const kLynels[] = {
    "DefeatedEnemyNum.Enemy_Lynel_Junior", "DefeatedEnemyNum.Enemy_Lynel_Middle", "DefeatedEnemyNum.Enemy_Lynel_Senior",
    "DefeatedEnemyNum.Enemy_Lynel_Dark", "DefeatedEnemyNum.Enemy_Lynel_Boss", "DefeatedEnemyNum.Enemy_Lynel_Boss_Middle",
    "DefeatedEnemyNum.Enemy_Lynel_Boss_Senior", "DefeatedEnemyNum.Enemy_Lynel_Boss_Dark", NULL,
};
static const char *const kFrox[] = {
    "DefeatedEnemyNum.Enemy_Mogurudo_Junior", "DefeatedEnemyNum.Enemy_Mogurudo_Middle",
    "DefeatedEnemyNum.Enemy_Mogurudo_Senior", NULL,
};
static const char *const kFlux[] = {
    "DefeatedEnemyNum.Enemy_Zonau_BlockMaster_Junior", "DefeatedEnemyNum.Enemy_Zonau_BlockMaster_Junior_Beginning",
    "DefeatedEnemyNum.Enemy_Zonau_BlockMaster_Middle", "DefeatedEnemyNum.Enemy_Zonau_BlockMaster_Senior", NULL,
};
static const char *const kGiants[] = {
    "DefeatedEnemyNum.Enemy_Golem_Junior", "DefeatedEnemyNum.Enemy_Golem_Junior_KeyCrystal",
    "DefeatedEnemyNum.Enemy_Golem_Middle", "DefeatedEnemyNum.Enemy_Golem_Senior", "DefeatedEnemyNum.Enemy_Golem_Fire",
    "DefeatedEnemyNum.Enemy_Golem_Fire_KeyCrystal", "DefeatedEnemyNum.Enemy_Golem_Ice",
    "DefeatedEnemyNum.Enemy_Golem_Ice_KeyCrystal", "DefeatedEnemyNum.Enemy_Golem_Fort_A",
    "DefeatedEnemyNum.Enemy_Golem_Fort_A_Wander", "DefeatedEnemyNum.Enemy_Giant_Junior",
    "DefeatedEnemyNum.Enemy_Giant_Junior_KeyCrystal", "DefeatedEnemyNum.Enemy_Giant_Middle",
    "DefeatedEnemyNum.Enemy_Giant_Senior", "DefeatedEnemyNum.Enemy_Giant_Bone", "DefeatedEnemyNum.Enemy_Giant_Bone_AllDay",
    "DefeatedEnemyNum.Enemy_Sandworm", NULL,
};
static const char *const kRematches[] = {
    "DefeatedEnemyNum.Enemy_DungeonBoss_Rito_Underground", "DefeatedEnemyNum.Enemy_DungeonBoss_Goron_Underground",
    "DefeatedEnemyNum.Enemy_DungeonBoss_Zora_Underground", "DefeatedEnemyNum.Enemy_DungeonBoss_Gerudo_Underground", NULL,
};

const AchDef ach_defs[] = {
    {"ultrahand", UI_MENU_ACH_ULTRAHAND, UI_MENU_ACH_ULTRAHAND_DESC, "Obj_OneTouchBond", ACH_STORY, .target = 1,
     .kind = ACH_FLAGS, .names = (const char *const[]){"IsGet.Obj_OneTouchBond", NULL}},
    {"recall", UI_MENU_ACH_RECALL, UI_MENU_ACH_RECALL_DESC, "Obj_ReverseRecorder", ACH_STORY, .target = 1,
     .kind = ACH_FLAGS, .names = (const char *const[]){"IsGet.Obj_ReverseRecorder", NULL}},
    {"paraglider", UI_MENU_ACH_PARAGLIDER, UI_MENU_ACH_PARAGLIDER_DESC, "Parasail", ACH_STORY, .target = 1,
     .kind = ACH_FLAGS, .names = (const char *const[]){"IsGet.Parasail", NULL}},
    {"autobuild", UI_MENU_ACH_AUTOBUILD, UI_MENU_ACH_AUTOBUILD_DESC, "Obj_AutoBuilder", ACH_STORY, .target = 1,
     .kind = ACH_FLAGS, .names = (const char *const[]){"IsGet.Obj_AutoBuilder", NULL}},
    {"purah_upgrades", UI_MENU_ACH_PURAH_UPGRADES, UI_MENU_ACH_PURAH_UPGRADES_DESC, "Obj_Camera", ACH_STORY, .target = 3,
     .kind = ACH_FLAGS, .names = kPadUpgrades},
    {"temple_wind", UI_MENU_ACH_TEMPLE_WIND, UI_MENU_ACH_TEMPLE_WIND_DESC, "Obj_SageSoul_Rito", ACH_STORY, .target = 1,
     .kind = ACH_FLAGS, .names = (const char *const[]){"IsGet.Obj_SageSoul_Rito", NULL}},
    {"temple_fire", UI_MENU_ACH_TEMPLE_FIRE, UI_MENU_ACH_TEMPLE_FIRE_DESC, "Obj_SageSoul_Goron", ACH_STORY, .target = 1,
     .kind = ACH_FLAGS, .names = (const char *const[]){"IsGet.Obj_SageSoul_Goron", NULL}},
    {"temple_water", UI_MENU_ACH_TEMPLE_WATER, UI_MENU_ACH_TEMPLE_WATER_DESC, "Obj_SageSoul_Zora", ACH_STORY, .target = 1,
     .kind = ACH_FLAGS, .names = (const char *const[]){"IsGet.Obj_SageSoul_Zora", NULL}},
    {"temple_lightning", UI_MENU_ACH_TEMPLE_LIGHTNING, UI_MENU_ACH_TEMPLE_LIGHTNING_DESC, "Obj_SageSoul_Gerudo", ACH_STORY, .target = 1,
     .kind = ACH_FLAGS, .names = (const char *const[]){"IsGet.Obj_SageSoul_Gerudo", NULL}},
    {"temple_spirit", UI_MENU_ACH_TEMPLE_SPIRIT, UI_MENU_ACH_TEMPLE_SPIRIT_DESC, "Obj_SageSoul_Zonau", ACH_STORY, .target = 1,
     .kind = ACH_FLAGS, .names = (const char *const[]){"IsGet.Obj_SageSoul_Zonau", NULL}},
    {"all_sages", UI_MENU_ACH_ALL_SAGES, UI_MENU_ACH_ALL_SAGES_DESC, "Obj_SageSoul_Zonau", ACH_STORY, .target = 5,
     .kind = ACH_FLAGS, .names = kVows},
    {"solemn_vows", UI_MENU_ACH_SOLEMN_VOWS, UI_MENU_ACH_SOLEMN_VOWS_DESC, "Obj_SageWill", ACH_STORY, .target = 5,
     .kind = ACH_FLAGS, .names = kSolemnVows},
    {"dragon_tears", UI_MENU_ACH_DRAGON_TEARS, UI_MENU_ACH_DRAGON_TEARS_DESC, "Obj_DRStone_Get", ACH_STORY, .target = 12,
     .kind = ACH_SUM, .names = (const char *const[]){"PlayNum_MemoryOfTheDragon", NULL}},
    {"master_sword", UI_MENU_ACH_MASTER_SWORD, UI_MENU_ACH_MASTER_SWORD_DESC, "Weapon_Sword_070", ACH_STORY, .target = 1,
     .kind = ACH_FLAGS, .names = (const char *const[]){"IsGet.Weapon_Sword_070", NULL}},
    {"demon_king", UI_MENU_ACH_DEMON_KING, UI_MENU_ACH_DEMON_KING_DESC, "Weapon_Sword_070", ACH_STORY, .target = 1,
     .kind = ACH_FLAGS, .names = (const char *const[]){"IsGameClear", NULL}},
    {"shrine_4", UI_MENU_ACH_SHRINE_4, UI_MENU_ACH_SHRINE_4_DESC, "Obj_DungeonClearSeal", ACH_LIGHT, .target = 4,
     .kind = ACH_NUMBERED, .names = (const char *const[]){"DungeonState.Dungeon%03d", NULL}, .count = 152, .value = CLEAR},
    {"shrine_25", UI_MENU_ACH_SHRINE_25, UI_MENU_ACH_SHRINE_25_DESC, "Obj_DungeonClearSeal", ACH_LIGHT, .target = 25,
     .kind = ACH_NUMBERED, .names = (const char *const[]){"DungeonState.Dungeon%03d", NULL}, .count = 152, .value = CLEAR},
    {"shrine_75", UI_MENU_ACH_SHRINE_75, UI_MENU_ACH_SHRINE_75_DESC, "Obj_DungeonClearSeal", ACH_LIGHT, .target = 75,
     .kind = ACH_NUMBERED, .names = (const char *const[]){"DungeonState.Dungeon%03d", NULL}, .count = 152, .value = CLEAR},
    {"shrine_152", UI_MENU_ACH_SHRINE_152, UI_MENU_ACH_SHRINE_152_DESC, "Obj_DungeonClearSeal", ACH_LIGHT, .target = 152,
     .kind = ACH_NUMBERED, .names = (const char *const[]){"DungeonState.Dungeon%03d", NULL}, .count = 152, .value = CLEAR},
    {"lightroot_10", UI_MENU_ACH_LIGHTROOT_10, UI_MENU_ACH_LIGHTROOT_10_DESC, "Obj_CheckPointHonor_00", ACH_LIGHT, .target = 10,
     .kind = ACH_NUMBERED, .names = (const char *const[]){"ArrivalPointState.CheckPoint%03d", NULL}, .count = 152, .value = OPEN},
    {"lightroot_60", UI_MENU_ACH_LIGHTROOT_60, UI_MENU_ACH_LIGHTROOT_60_DESC, "Obj_CheckPointHonor_00", ACH_LIGHT, .target = 60,
     .kind = ACH_NUMBERED, .names = (const char *const[]){"ArrivalPointState.CheckPoint%03d", NULL}, .count = 152, .value = OPEN},
    {"lightroot_120", UI_MENU_ACH_LIGHTROOT_120, UI_MENU_ACH_LIGHTROOT_120_DESC, "Obj_CheckPointHonor_00", ACH_LIGHT, .target = 120,
     .kind = ACH_NUMBERED, .names = (const char *const[]){"ArrivalPointState.CheckPoint%03d", NULL}, .count = 152, .value = OPEN},
    {"skyview_towers", UI_MENU_ACH_SKYVIEW_TOWERS, UI_MENU_ACH_SKYVIEW_TOWERS_DESC, "Parasail", ACH_LIGHT, .target = 15,
     .kind = ACH_SUM, .names = (const char *const[]){"MapOpenNumber", NULL}},
    {"korok_10", UI_MENU_ACH_KOROK_10, UI_MENU_ACH_KOROK_10_DESC, "Obj_KorokNuts", ACH_EXPLORE, .target = 10,
     .kind = ACH_KOROKS},
    {"korok_100", UI_MENU_ACH_KOROK_100, UI_MENU_ACH_KOROK_100_DESC, "Obj_KorokNuts", ACH_EXPLORE, .target = 100,
     .kind = ACH_KOROKS},
    {"korok_441", UI_MENU_ACH_KOROK_441, UI_MENU_ACH_KOROK_441_DESC, "Obj_KorokNuts", ACH_EXPLORE, .target = 441,
     .kind = ACH_KOROKS},
    {"korok_1000", UI_MENU_ACH_KOROK_1000, UI_MENU_ACH_KOROK_1000_DESC, "Obj_ProofKorok", ACH_EXPLORE, .target = 1000, .extra = true,
     .kind = ACH_KOROKS},
    {"great_fairies", UI_MENU_ACH_GREAT_FAIRIES, UI_MENU_ACH_GREAT_FAIRIES_DESC, "Armor_001_Upper", ACH_EXPLORE, .target = 4,
     .kind = ACH_SUM, .names = (const char *const[]){"FairyRevivalNum", NULL}},
    {"stables_all", UI_MENU_ACH_STABLES_ALL, UI_MENU_ACH_STABLES_ALL_DESC, "Obj_SubstituteCloth_21", ACH_EXPLORE, .target = 15,
     .kind = ACH_FLAGS, .names = kStables},
    {"wells_all", UI_MENU_ACH_WELLS_ALL, UI_MENU_ACH_WELLS_ALL_DESC, "Obj_CaveWellHonor_00", ACH_EXPLORE, .target = 58,
     .kind = ACH_SUM, .names = (const char *const[]){"WellDiscoverNumCurrent", NULL}},
    {"bubbul_25", UI_MENU_ACH_BUBBUL_25, UI_MENU_ACH_BUBBUL_25_DESC, "CaveMasterMedal", ACH_EXPLORE, .target = 25,
     .kind = ACH_SET, .hashes = kBubbulGems, .count = COUNT(kBubbulGems)},
    {"bubbul_147", UI_MENU_ACH_BUBBUL_147, UI_MENU_ACH_BUBBUL_147_DESC, "CaveMasterMedal", ACH_EXPLORE, .target = 147,
     .kind = ACH_SET, .hashes = kBubbulGems, .count = COUNT(kBubbulGems)},
    {"gazette_all", UI_MENU_ACH_GAZETTE_ALL, UI_MENU_ACH_GAZETTE_ALL_DESC, "Obj_SubstituteCloth_11", ACH_EXPLORE, .target = 1,
     .kind = ACH_FLAGS, .names = (const char *const[]){"Tribune_AllClear", NULL}},
    {"earthwake", UI_MENU_ACH_EARTHWAKE, UI_MENU_ACH_EARTHWAKE_DESC, "Obj_HiddenScroll_00", ACH_EXPLORE, .target = 1,
     .kind = ACH_FLAGS, .names = (const char *const[]){"IsGet.Obj_HiddenScroll_00", NULL}},
    {"flux_construct", UI_MENU_ACH_FLUX_CONSTRUCT, UI_MENU_ACH_FLUX_CONSTRUCT_DESC, "Obj_DefeatHonor_04", ACH_COMBAT, .target = 1,
     .kind = ACH_SUM, .names = kFlux},
    {"frox_slayer", UI_MENU_ACH_FROX_SLAYER, UI_MENU_ACH_FROX_SLAYER_DESC, "Obj_DefeatHonor_03", ACH_COMBAT, .target = 1,
     .kind = ACH_SUM, .names = kFrox},
    {"gleeok_first", UI_MENU_ACH_GLEEOK_FIRST, UI_MENU_ACH_GLEEOK_FIRST_DESC, "Obj_DefeatHonor_05", ACH_COMBAT, .target = 1,
     .kind = ACH_SUM, .names = kGleeoks},
    {"king_gleeok", UI_MENU_ACH_KING_GLEEOK, UI_MENU_ACH_KING_GLEEOK_DESC, "Obj_DefeatHonor_05", ACH_COMBAT, .target = 1,
     .kind = ACH_SUM, .names = (const char *const[]){"DefeatedEnemyNum.Enemy_Drake_Mix", NULL}},
    {"lynel_hunter", UI_MENU_ACH_LYNEL_HUNTER, UI_MENU_ACH_LYNEL_HUNTER_DESC, "Weapon_Bow_030", ACH_COMBAT, .target = 5,
     .kind = ACH_SUM, .names = kLynels},
    {"phantom_ganon", UI_MENU_ACH_PHANTOM_GANON, UI_MENU_ACH_PHANTOM_GANON_DESC, "Weapon_Sword_070", ACH_COMBAT, .target = 1,
     .kind = ACH_SUM, .names = (const char *const[]){"DefeatedEnemyNum.Enemy_PhantomGanon", NULL}},
    {"kohga_final", UI_MENU_ACH_KOHGA_FINAL, UI_MENU_ACH_KOHGA_FINAL_DESC, "Obj_AutoBuilderDraftAssassin_00", ACH_COMBAT, .target = 1,
     .kind = ACH_SUM, .names = (const char *const[]){"KohgaFinal", NULL}},
    {"depths_rematch", UI_MENU_ACH_DEPTHS_REMATCH, UI_MENU_ACH_DEPTHS_REMATCH_DESC, "Obj_DefeatHonor_00", ACH_COMBAT, .target = 4,
     .kind = ACH_SUM, .names = kRematches},
    {"talus_hinox_molduga", UI_MENU_ACH_TALUS_HINOX_MOLDUGA, UI_MENU_ACH_TALUS_HINOX_MOLDUGA_DESC, "Obj_DefeatHonor_01", ACH_COMBAT, .target = 20,
     .kind = ACH_SUM, .names = kGiants},
    {"monster_medals", UI_MENU_ACH_MONSTER_MEDALS, UI_MENU_ACH_MONSTER_MEDALS_DESC, "Obj_DefeatHonor_05", ACH_COMBAT, .target = 6, .extra = true,
     .kind = ACH_FLAGS, .names = kMedals},
    {"hylian_shield", UI_MENU_ACH_HYLIAN_SHIELD, UI_MENU_ACH_HYLIAN_SHIELD_DESC, "Weapon_Shield_030", ACH_COLLECT, .target = 1,
     .kind = ACH_FLAGS, .names = (const char *const[]){"IsGet.Weapon_Shield_030", NULL}},
    {"hearts_20", UI_MENU_ACH_HEARTS_20, UI_MENU_ACH_HEARTS_20_DESC, "Obj_HeartUtuwa_A_01", ACH_COLLECT, .target = 20,
     .kind = ACH_SUM, .names = (const char *const[]){"PlayerStatus.MaxLife", NULL}, .unit = 4},
    {"stamina_max", UI_MENU_ACH_STAMINA_MAX, UI_MENU_ACH_STAMINA_MAX_DESC, "Obj_EnergyUtuwa_A_01", ACH_COLLECT, .target = 15,
     .kind = ACH_REAL, .names = (const char *const[]){"PlayerStatus.MaxStamina", NULL}, .unit = 200},
    {"battery_max", UI_MENU_ACH_BATTERY_MAX, UI_MENU_ACH_BATTERY_MAX_DESC, "Obj_Battery_Get_Capacity48", ACH_COLLECT, .target = 48,
     .kind = ACH_REAL, .names = (const char *const[]){"PlayerStatus.MaxEnergy", NULL}, .unit = 1000},
    {"compendium_100", UI_MENU_ACH_COMPENDIUM_100, UI_MENU_ACH_COMPENDIUM_100_DESC, "Obj_Camera", ACH_COLLECT, .target = 100,
     .kind = ACH_CHANGED, .hashes = kCompendium, .count = COUNT(kCompendium), .value = UNOPENED},
    {"compendium_all", UI_MENU_ACH_COMPENDIUM_ALL, UI_MENU_ACH_COMPENDIUM_ALL_DESC, "Obj_Camera", ACH_COLLECT, .target = 509,
     .kind = ACH_CHANGED, .hashes = kCompendium, .count = COUNT(kCompendium), .value = UNOPENED},
    {"recipes_50", UI_MENU_ACH_RECIPES_50, UI_MENU_ACH_RECIPES_50_DESC, "Item_Cook_A_01", ACH_COLLECT, .target = 50,
     .kind = ACH_SET, .hashes = kRecipes, .count = COUNT(kRecipes)},
    {"armor_50", UI_MENU_ACH_ARMOR_50, UI_MENU_ACH_ARMOR_50_DESC, "Armor_001_Head", ACH_COLLECT, .target = 50,
     .kind = ACH_SET, .hashes = kArmor, .count = COUNT(kArmor)},
    {"legend_of_kingdom", UI_MENU_ACH_LEGEND_OF_KINGDOM, UI_MENU_ACH_LEGEND_OF_KINGDOM_DESC, "Weapon_Sword_070", ACH_COLLECT, .target = 1,
     .kind = ACH_ALL},
};
const int ach_count = COUNT(ach_defs);
_Static_assert(COUNT(ach_defs) <= ACH_MOST, "raise ACH_MOST");
