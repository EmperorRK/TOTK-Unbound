// Mandarin Pinyin conversion and search matching for CJK item, actor, and menu names.
// Lets Chinese players using a controller or on-screen keyboard search Hanzi names by pinyin
// without an IME (e.g. "luyu" -> 鲈鱼, "kaoluyu" -> 烤鲈鱼, "ly" -> 鲈鱼, "lv"/"lu" -> 绿).
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Toneless lowercase ASCII pinyin for a CJK Unified Ideograph (U+4E00..U+9FFF), with ü -> 'v'.
// Returns NULL if cp is not in the table.
const char *pinyin_of(uint32_t cp);

// 1 if the UTF-8 string contains any CJK Unified Ideograph (U+4E00..U+9FFF).
int pinyin_has_cjk(const char *utf8);

// Expands a UTF-8 string into lowercase searchable pinyin forms (joined + space-separated + initials,
// plus 'u' variants for any 'v' syllables) into out[0..cap-1]. Returns bytes written (excluding NUL).
size_t pinyin_expand(const char *utf8, char *out, size_t cap);

// 1 if needle matches haystack_utf8 either directly (ASCII case-insensitive substring) or via pinyin
// (supports joined "kaoluyu", spaced "kao lu yu", partial syllable "yu", initials "kly", and ü/v/u).
int pinyin_match(const char *haystack_utf8, const char *needle_utf8);

#ifdef __cplusplus
}
#endif
