// The game's save layout (GameDataList) with longer weapon, bow and shield pouches (runtime/pouch_schema.c).
#pragma once
#include <stddef.h>
#include <stdint.h>

#define POUCH_PLACES 100   // weapons, bows and shields each; the game has 20, 14 and 20

#ifdef __cplusplus
extern "C" {
#endif

// One column of a pouch in the save: an array of 2 * places values, for the inventory in use and a second one.
enum { POUCH_INT, POUCH_ENUM, POUCH_BOOL, POUCH_NAME };   // 4 bytes, 4 bytes, one bit, 64 bytes a value
typedef struct { uint32_t hash; uint8_t kind, file, pouch; } PouchColumn;   // file: 0 progress.sav, 6 direct_file_save_related.sav
typedef struct { uint32_t content, valid; int places, open; } Pouch;              // hashes of the table and of the open places; places the game has, and has open at first
extern const PouchColumn pouch_columns[];
extern const int pouch_ncolumns;
extern const Pouch pouches[3];                                               // weapons, bows, shields

// A copy of the GameDataList raw[0..n) (BYML 7, either byte order) with POUCH_PLACES places in each pouch, malloc'd into
// *out. 0 when a pouch is not laid out as the game's, *why says what differs; raw is only read.
// open: a new game starts with the extra places open.
int pouch_schema_expand(const uint8_t *raw, size_t n, int open, uint8_t **out, size_t *out_n, const char **why);

#ifdef __cplusplus
}
#endif
