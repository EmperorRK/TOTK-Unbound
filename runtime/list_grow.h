// Growing entries of the game's save layout, GameData/GameDataList (BYML 7, either byte order): the parts that
// runtime/house_schema.c and runtime/pouch_schema.c share. Uses nothing else of the runtime, so tests build it alone.
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { LIST_STRING = 0xa0, LIST_ARRAY = 0xc0, LIST_DICT = 0xc1, LIST_STRINGS = 0xc2, LIST_BOOL = 0xd0, LIST_INT = 0xd1,
       LIST_FLOAT = 0xd2, LIST_UINT = 0xd3 };
#define LIST_BITS(n) (((n) + 31) / 32 * 4)   // bytes n bools take in a save

// The copy being changed: n bytes used of cap, the first `source` of them the original's. `why` is the first complaint.
typedef struct { uint8_t *p; size_t n, cap, source; int big; uint32_t keys; const char *why; } Doc;

uint32_t list_rd(const Doc *d, size_t at);
void list_wr(Doc *d, size_t at, uint32_t v);
int list_bad(Doc *d, const char *why);   // 0
int list_open(Doc *d, size_t *data, size_t *meta);
// Where the value of a dictionary's key of this type (an int or uint) lies, or 0
size_t list_typed(const Doc *d, size_t dict, const char *key, uint8_t type);
size_t list_number(const Doc *d, size_t dict, const char *key);
size_t list_array(const Doc *d, size_t at, uint8_t type, uint32_t *len);
int64_t list_count(const Doc *d, size_t at, uint8_t type);   // children of the array, dictionary or string table, or -1
const char *list_string(const Doc *d, uint32_t i);   // the value of a LIST_STRING, or NULL
size_t list_record(const Doc *d, size_t data, const char *kind, uint32_t hash);
int list_members(Doc *d, size_t entry, const uint32_t *want, int nwant, int exact);
int list_resize(Doc *d, size_t entry, uint32_t from, uint32_t to);   // its "Size"
size_t list_first(Doc *d, size_t entry, uint8_t type, uint32_t from);   // its `from` first values, or 0
int list_grow(Doc *d, size_t entry, uint8_t type, uint32_t from, uint32_t to);   // more of them, all as the first
int list_save_larger(Doc *d, size_t meta, uint32_t file, uint32_t bytes);

// `change` on a copy of raw[0..n) with `room` bytes to grow into, malloc'd into *out; 0 and *why when it says no.
int list_expand(const uint8_t *raw, size_t n, size_t room, int (*change)(Doc *), uint8_t **out, size_t *out_n, const char **why);

#ifdef __cplusplus
}
#endif
