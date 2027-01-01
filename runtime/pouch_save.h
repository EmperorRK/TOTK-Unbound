// A save's weapon, bow and shield pouches in another length (runtime/pouch_save.c).
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { POUCH_SAVE_ODD = -2,     // not a save this can read: use it as it is, *why says why
       POUCH_SAVE_LOSES = -1,   // an item stands past the places asked for: not converted
       POUCH_SAVE_SAME = 0,     // it has these lengths already
       POUCH_SAVE_MADE = 1 };   // *out is the converted save, malloc'd

// in[0..n) is progress.sav (file 0) or direct_file_save_related.sav (file 6); places[] is for weapons, bows, shields.
// Every item keeps its inventory and its slot, everything else its value. in is only read.
int pouch_save_fit(const uint8_t *in, size_t n, int file, const int places[3], uint8_t **out, size_t *out_n, const char **why);

// The number of places each pouch needs for its items, by progress.sav: the last used slot of either inventory + 1.
// 0 when it cannot be read.
int pouch_save_used(const uint8_t *in, size_t n, int used[3]);

// How many bytes at the start of a save hold its table; 0: not a save. in needs its first 0x20 bytes only, n is the file's size.
size_t pouch_save_table(const uint8_t *in, size_t n);

// Where the length of pouch column i (pouch_schema.h) stands, by the table alone; 0 when it is not there.
size_t pouch_save_length_at(const uint8_t *in, size_t n, int i);

// Has every pouch this many places? Reads the table and the lengths only. 0 also when it cannot be read.
int pouch_save_is(const uint8_t *in, size_t n, int file, int places);

// Adds to the open places of the inventory in use, within least[]..most[]. 0 when progress.sav cannot be read.
int pouch_save_open(uint8_t *save, size_t n, const int add[3], const int least[3], const int most[3]);

#ifdef __cplusplus
}
#endif
