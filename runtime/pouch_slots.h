// 100 places each for weapons, bows and shields (runtime/pouch_slots.c, TOTK_POUCH_SLOTS).
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// GameData/GameDataList.Product.<n>.byml.zs with the longer pouches, for rom_made.c change: 0 when neither the setting nor
// a save asks for them; in NULL only asks that.
int pouch_slots_schema_build(const void *in, size_t n, const void *zsdic, size_t zsdic_n, void **out, size_t *out_n);
// Whether that list is served this start. Without it the pouches are the game's, and the start ends here,
// with the reason for the player, when a save has items in the extra places.
void pouch_slots_served(int served);
// Whether to keep a backup of the save as it is now: the extra places are asked for, and no save has an item in one yet, so
// this is the last one that loads anywhere else.
int pouch_slots_keep_save(void);
int pouch_slots_refused(void);   // the setting is on, but a mod's save layout or code keeps the game's pouches

// Which of a save's files hold pouches, by the file's name in the slot's folder: 0 progress.sav, 6
// direct_file_save_related.sav, -1 any other
int pouch_slots_file(const char *leaf);
// The file as this start's game has to see it. 1: *out is that, malloc'd. 0: as it is. -1: the game would lose items by
// reading it.
int pouch_slots_to_game(int file, const uint8_t *in, size_t n, uint8_t **out, size_t *out_n);
// What the game wrote, as it goes on the disk: in the game's own length unless an item needs an extra place. 1 or 0.
int pouch_slots_to_disk(int file, const uint8_t *in, size_t n, uint8_t **out, size_t *out_n);

#ifdef __cplusplus
}
#endif
