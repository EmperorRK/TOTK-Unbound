// Human-friendly room codes (e.g. HYRULE-4829) for co-op room discovery.
// 64 Hyrule-themed words x 9000 four-digit numbers (1000..9999) = 576,000 active codes.
#pragma once
#include "coop_net.h"
#include <ctype.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { COOP_ROOM_CODE_CAP = 24 };

static const char *const kCoopRoomWords[64] = {
    "HYRULE",  "KOROK",   "ZELDA",   "EPONA",   "SHRINE",  "ZONAI",   "GORON",   "ZORA",
    "RITO",    "GERUDO",  "SHEIKAH", "HYLIA",   "LANAYRU", "ELDIN",   "FARON",   "HEBRA",
    "AKKALA",  "NECLUDA", "HATENO",  "LURELIN", "TARREY",  "LOOKOUT", "SKYVIEW", "DEPTHS",
    "CHASM",   "TOWER",   "TEMPLE",  "CASTLE",  "BRIDGE",  "STABLE",  "FOREST",  "VALLEY",
    "CANYON",  "DESERT",  "ISLAND",  "SUMMIT",  "SPRING",  "CAVERN",  "GROTTO",  "RUINS",
    "CITADEL", "SANCTUM", "FORGE",   "QUARTZ",  "LIGHT",   "BLOOD",   "AMBER",   "OPAL",
    "RUBY",    "TOPAZ",   "DIAMOND", "MASTER",  "SHIELD",  "ARROW",   "GLIDER",  "ROCKET",
    "TURBINE", "BATTERY", "CRYSTAL", "STAR",    "HEART",   "STAMINA", "SAGE",    "TRIFORCE",
};

// Generates a random room code such as "HYRULE-4829". Returns 1 on success, 0 if CSPRNG failed.
static inline int coop_room_code_generate(char out[COOP_ROOM_CODE_CAP]) {
    uint8_t r[4];
    if (!coop_random_bytes(r, sizeof r)) return 0;
    unsigned word = r[0] & 63u;
    unsigned num = 1000u + (((unsigned)r[1] << 8 | r[2]) % 9000u);
    snprintf(out, COOP_ROOM_CODE_CAP, "%s-%04u", kCoopRoomWords[word], num);
    return 1;
}

// Normalizes user input ("hyrule-4829", "hyrule 4829", "HYRULE4829") to "HYRULE-4829".
// Accepts 3..12 ASCII letters followed by optional separator ('-' or space) and exactly 4 digits.
// Returns 1 on valid room code, 0 otherwise.
static inline int coop_room_code_normalize(const char *in, char out[COOP_ROOM_CODE_CAP]) {
    if (!in) return 0;
    while (*in == ' ' || *in == '\t') in++;
    char word[16];
    size_t wn = 0;
    while (*in && isalpha((unsigned char)*in)) {
        if (wn >= 12) return 0;
        word[wn++] = (char)toupper((unsigned char)*in++);
    }
    if (wn < 3) return 0;
    word[wn] = 0;
    if (*in == '-' || *in == ' ') in++;
    char digits[5];
    size_t dn = 0;
    while (*in && isdigit((unsigned char)*in)) {
        if (dn >= 4) return 0;
        digits[dn++] = *in++;
    }
    if (dn != 4) return 0;
    digits[4] = 0;
    while (*in == ' ' || *in == '\t' || *in == '\r' || *in == '\n') in++;
    if (*in) return 0;
    snprintf(out, COOP_ROOM_CODE_CAP, "%s-%s", word, digits);
    return 1;
}

// True when text is a room code rather than a hostname/IP (contains no '.' or ':').
static inline int coop_looks_like_room_code(const char *s) {
    char tmp[COOP_ROOM_CODE_CAP];
    if (!s || strchr(s, '.') || strchr(s, ':')) return 0;
    return coop_room_code_normalize(s, tmp);
}
