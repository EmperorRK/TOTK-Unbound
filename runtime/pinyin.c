// Mandarin Pinyin conversion and search matching (pinyin.h).
#include "pinyin.h"
#include "cfg.h"

#include <ctype.h>
#include <string.h>

#include "pinyin_table.inc"

static size_t utf8_next(const char *s, uint32_t *cp) {
    unsigned char c = (unsigned char)s[0];
    if (c < 0x80) { *cp = c; return 1; }
    if ((c & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) {
        *cp = ((uint32_t)(c & 0x1F) << 6) | (uint32_t)(s[1] & 0x3F);
        return 2;
    }
    if ((c & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
        *cp = ((uint32_t)(c & 0x0F) << 12) | ((uint32_t)(s[1] & 0x3F) << 6) | (uint32_t)(s[2] & 0x3F);
        return 3;
    }
    if ((c & 0xF8) == 0xF0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80 && (s[3] & 0xC0) == 0x80) {
        *cp = ((uint32_t)(c & 0x07) << 18) | ((uint32_t)(s[1] & 0x3F) << 12) |
              ((uint32_t)(s[2] & 0x3F) << 6) | (uint32_t)(s[3] & 0x3F);
        return 4;
    }
    *cp = c;
    return 1;
}

const char *pinyin_of(uint32_t cp) {
    if (cp < PINYIN_START || cp > PINYIN_END) return NULL;
    uint16_t idx = kPinyinIndex[cp - PINYIN_START];
    return idx ? kPinyinSyllables[idx] : NULL;
}

int pinyin_has_cjk(const char *utf8) {
    if (!utf8) return 0;
    for (const char *p = utf8; *p;) {
        uint32_t cp = 0;
        p += utf8_next(p, &cp);
        if (cp >= PINYIN_START && cp <= PINYIN_END) return 1;
    }
    return 0;
}

static void append_str(char *out, size_t cap, size_t *pos, const char *s) {
    while (*s && *pos + 1 < cap) out[(*pos)++] = *s++;
}

static void append_ch(char *out, size_t cap, size_t *pos, char c) {
    if (*pos + 1 < cap) out[(*pos)++] = c;
}

size_t pinyin_expand(const char *utf8, char *out, size_t cap) {
    if (!cfg_bool("TOTK_PINYIN_SEARCH")) return 0;
    if (!out || !cap) return 0;
    out[0] = 0;
    if (!utf8 || !*utf8) return 0;

    char joined[512], spaced[768], initials[128];
    size_t jn = 0, sn = 0, in = 0;
    int has_v = 0;

    for (const char *p = utf8; *p;) {
        uint32_t cp = 0;
        p += utf8_next(p, &cp);
        const char *syl = pinyin_of(cp);
        if (syl) {
            if (sn && spaced[sn - 1] != ' ') append_ch(spaced, sizeof spaced, &sn, ' ');
            append_str(joined, sizeof joined, &jn, syl);
            append_str(spaced, sizeof spaced, &sn, syl);
            append_ch(initials, sizeof initials, &in, syl[0]);
            if (strchr(syl, 'v')) has_v = 1;
        } else if (cp < 0x80) {
            char c = (char)tolower((unsigned char)cp);
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
                append_ch(joined, sizeof joined, &jn, c);
                append_ch(spaced, sizeof spaced, &sn, c);
            } else {
                if (jn && joined[jn - 1] != ' ') append_ch(joined, sizeof joined, &jn, ' ');
                if (sn && spaced[sn - 1] != ' ') append_ch(spaced, sizeof spaced, &sn, ' ');
            }
        }
    }
    joined[jn] = 0;
    spaced[sn] = 0;
    initials[in] = 0;

    size_t w = 0;
    append_str(out, cap, &w, joined);
    if (sn && strcmp(joined, spaced)) {
        append_ch(out, cap, &w, ' ');
        append_str(out, cap, &w, spaced);
    }
    if (in >= 2) {
        append_ch(out, cap, &w, ' ');
        append_str(out, cap, &w, initials);
    }
    if (has_v) {
        // Also emit a 'u' variant for ü syllables (e.g. 绿 -> lv and lu)
        append_ch(out, cap, &w, ' ');
        for (size_t i = 0; i < jn && w + 1 < cap; i++)
            out[w++] = joined[i] == 'v' ? 'u' : joined[i];
    }
    out[w] = 0;
    return w;
}

static int ci_contains(const char *hay, const char *needle) {
    if (!*needle) return 1;
    for (; *hay; hay++) {
        size_t i = 0;
        while (needle[i] && tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) i++;
        if (!needle[i]) return 1;
    }
    return 0;
}

static void normalize_query(const char *in, char *out, size_t cap) {
    size_t w = 0;
    for (const char *p = in; *p && w + 1 < cap;) {
        uint32_t cp = 0;
        p += utf8_next(p, &cp);
        if (cp == 0x00FC || cp == 0x00DC) {   // ü / Ü -> v
            out[w++] = 'v';
        } else if (cp < 0x80) {
            out[w++] = (char)tolower((unsigned char)cp);
        }
    }
    out[w] = 0;
}

int pinyin_match(const char *haystack_utf8, const char *needle_utf8) {
    if (!needle_utf8 || !*needle_utf8) return 1;
    if (!haystack_utf8 || !*haystack_utf8) return 0;
    if (ci_contains(haystack_utf8, needle_utf8)) return 1;
    if (!pinyin_has_cjk(haystack_utf8)) return 0;

    char q[256];
    normalize_query(needle_utf8, q, sizeof q);
    if (!q[0]) return 0;

    char expanded[1536];
    if (!pinyin_expand(haystack_utf8, expanded, sizeof expanded)) return 0;

    // Match every space-separated word in the query against the expanded pinyin string
    const char *p = q;
    while (*p) {
        while (*p == ' ') p++;
        if (!*p) break;
        const char *end = p;
        while (*end && *end != ' ') end++;
        char word[128];
        size_t len = (size_t)(end - p);
        if (len >= sizeof word) len = sizeof word - 1;
        memcpy(word, p, len);
        word[len] = 0;
        if (!strstr(expanded, word)) return 0;
        p = end;
    }
    return 1;
}
