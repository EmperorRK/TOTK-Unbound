// Synthetic ActorInfo table. Compile with clang -std=gnu11 -Iruntime.
#include "pouch_icon_alias.h"
#include <assert.h>
#include <stdio.h>

static void word(uint8_t *p, uint32_t v) {
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i));
}

static void strings(uint8_t *p, const char **values, unsigned count) {
    word(p, BY_TABLE | count << 8);
    unsigned at = 8 + 4 * count;
    for (unsigned i = 0; i < count; i++) {
        word(p + 4 + 4 * i, at);
        strcpy((char *)p + at, values[i]);
        at += (unsigned)strlen(values[i]) + 1;
    }
    word(p + 4 + 4 * count, at);
}

int main(void) {
    uint8_t file[320] = {'Y', 'B', 7};
    const char *keys[] = {"__RowId", "ActorName"};
    const char *names[] = {"Zed", "Shared", "Alpha", "Other", "../invalid"};
    word(file + 4, 16);
    word(file + 8, 64);
    word(file + 12, 144);
    strings(file + 16, keys, 2);
    strings(file + 64, names, 5);
    word(file + 144, BY_ARRAY | 4 << 8);
    const unsigned ids[] = {0, 2, 0, 3};
    for (int i = 0; i < 4; i++) {
        uint8_t *row = file + 176 + 20 * i;
        file[148 + i] = BY_DICT;
        word(file + 152 + 4 * i, (uint32_t)(row - file));
        word(row, BY_DICT | 2 << 8);
        word(row + 4, (uint32_t)BY_STR << 24);
        word(row + 8, ids[i]);
        word(row + 12, ((uint32_t)BY_STR << 24) | 1);
        word(row + 16, i == 3 ? 4 : 1);
    }
    PouchIconAliases aliases = {0};
    assert(pouch_icon_alias_build(&aliases, file, sizeof file));
    assert(!strcmp(pouch_icon_alias_of(&aliases, "Alpha"), "Shared"));
    assert(!strcmp(pouch_icon_alias_of(&aliases, "Zed"), "Shared"));
    assert(!pouch_icon_alias_of(&aliases, "Other"));
    free(aliases.items);
    aliases = (PouchIconAliases){0};
    word(file + 176 + 40 + 16, 3);
    assert(pouch_icon_alias_build(&aliases, file, sizeof file));
    assert(!pouch_icon_alias_of(&aliases, "Zed"));
    free(aliases.items);
    aliases = (PouchIconAliases){0};
    assert(!pouch_icon_alias_build(&aliases, file, 159));
    assert(!aliases.items && !aliases.n);
    assert(!pouch_icon_safe_stem("..") && !pouch_icon_safe_stem("a/b") && !pouch_icon_safe_stem("a\\b"));
    puts("pouch_icon_alias_test: passed");
}
