// Right-to-Left (Arabic / Hebrew) contextual shaping and bidirectional visual reordering.
// Supports both UTF-8 (ImGui menu / user translations / subtitles) and UTF-16LE (game MSBT strings
// with 0x000E control-tag preservation). Never ships any game assets.
#pragma once
#include <stddef.h>
#include <stdint.h>

// 1 if the UTF-8 string contains any Arabic or Hebrew code point.
int rtl_has_rtl_utf8(const char *utf8);

// 1 if the UTF-16 string contains any Arabic or Hebrew code point.
int rtl_has_rtl_utf16(const uint16_t *utf16, size_t len);

// Shapes Arabic letters (including Lam-Alef ligatures) and visually reorders RTL lines in a UTF-8
// string into out[0..cap-1] (NUL-terminated). Preserves newlines, embedded LTR runs (Latin/digits),
// and mirrors paired brackets in RTL runs. Returns the output byte length (excluding NUL).
size_t rtl_shape_reorder_utf8(const char *in, char *out, size_t cap);

// Shapes Arabic letters (including Lam-Alef ligatures) and visually reorders RTL lines in a UTF-16
// string of `in_len` code units into out[0..out_cap-1]. Preserves TotK MSBT control tags
// (0x000E <group> <type> <byte_len> <payload...>) intact without reversing them.
// Returns the number of UTF-16 code units written (excluding optional NUL).
size_t rtl_shape_reorder_utf16(const uint16_t *in, size_t in_len, uint16_t *out, size_t out_cap);

// Shape the UTF-16LE TXT2 section of a decompressed message file in place.
void rtl_shape_msbt(uint8_t *data, size_t size);
