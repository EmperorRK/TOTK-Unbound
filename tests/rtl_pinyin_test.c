// Unit tests for runtime/rtl_text.c, runtime/pinyin.c, and runtime/save_profile.c.
// Compiled standalone with clang (no game files required).
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pinyin.h"
#include "rtl_text.h"
#include "save_profile.h"

int cfg_bool(const char *name) { return !strcmp(name, "TOTK_PINYIN_SEARCH"); }
void rt_log(const char *format, ...) { (void)format; }
uint8_t *plat_file_read(const char *path, uint64_t *size) {
    (void)path;
    *size = 0;
    return NULL;
}

static void test_rtl_arabic_shaping_and_bidi(void) {
    // Plain Latin is untouched
    char out[512];
    assert(!rtl_has_rtl_utf8("Hello World 123"));
    rtl_shape_reorder_utf8("Hello World 123", out, sizeof out);
    assert(!strcmp(out, "Hello World 123"));

    // Arabic word: مرحبا (MEEM 0645, REH 0631, HAH 062D, BEH 0628, ALEF 0627)
    // Logical shaped forms:
    //   MEEM initial (FEE3), REH final (FEAE), HAH initial (FEA3), BEH medial (FE92), ALEF final (FE8E)
    // Visually reversed: FE8E, FE92, FEA3, FEAE, FEE3
    const uint16_t marhaba[] = {0x0645, 0x0631, 0x062D, 0x0628, 0x0627};
    uint16_t u16_out[64];
    size_t n = rtl_shape_reorder_utf16(marhaba, 5, u16_out, 64);
    assert(n == 5);
    assert(u16_out[0] == 0xFE8E);
    assert(u16_out[1] == 0xFE92);
    assert(u16_out[2] == 0xFEA3);
    assert(u16_out[3] == 0xFEAE);
    assert(u16_out[4] == 0xFEE3);

    // Lam-Alef ligature: لا (LAM 0644 + ALEF 0627) -> U+FEFB (isolated)
    const uint16_t la[] = {0x0644, 0x0627};
    n = rtl_shape_reorder_utf16(la, 2, u16_out, 64);
    assert(n == 1 && u16_out[0] == 0xFEFB);

    // Final Lam-Alef after dual-joining letter: بلا (BEH 0628 + LAM 0644 + ALEF 0627)
    // Logical: BEH initial (FE91) + LAM-ALEF final (FEFC) -> Visual: FEFC, FE91
    const uint16_t bila[] = {0x0628, 0x0644, 0x0627};
    n = rtl_shape_reorder_utf16(bila, 3, u16_out, 64);
    assert(n == 2 && u16_out[0] == 0xFEFC && u16_out[1] == 0xFE91);

    // Mixed RTL + LTR number + bracket mirroring: "سلام (123)"
    // Numbers "123" must stay left-to-right, and '(' / ')' must mirror in RTL context
    const uint16_t mixed[] = {0x0633, 0x0644, 0x0627, 0x0645, ' ', '(', '1', '2', '3', ')'};
    n = rtl_shape_reorder_utf16(mixed, 10, u16_out, 64);
    assert(n == 9);   // LAM+ALEF becomes ligature (10 -> 9)
    // Find "123" in output — must remain in LTR order '1', '2', '3'
    int found_123 = 0;
    for (size_t i = 0; i + 2 < n; i++) {
        if (u16_out[i] == '1' && u16_out[i + 1] == '2' && u16_out[i + 2] == '3') found_123 = 1;
    }
    assert(found_123);

    // MSBT control tag preservation: 0x000E <group=0> <type=3> <bytes=2> <payload=0x0001>
    const uint16_t with_tag[] = {0x000E, 0x0000, 0x0003, 0x0002, 0x0001, 0x05E9, 0x05DC, 0x05D5, 0x05DD}; // tag + שלום
    n = rtl_shape_reorder_utf16(with_tag, 9, u16_out, 64);
    assert(n == 9);
    // Tag sequence must remain intact (0x000E, 0x0000, 0x0003, 0x0002, 0x0001) at the end after RTL reversal
    assert(u16_out[4] == 0x000E && u16_out[5] == 0x0000 && u16_out[6] == 0x0003 &&
           u16_out[7] == 0x0002 && u16_out[8] == 0x0001);
    // Hebrew שלום reversed visually: ם ו ל ש
    assert(u16_out[0] == 0x05DD && u16_out[1] == 0x05D5 && u16_out[2] == 0x05DC && u16_out[3] == 0x05E9);

    // UTF-8 Hebrew with niqqud stays attached to its base letter
    const char *he_utf8 = "\xd7\xa9\xd7\x9c\xd7\x95\xd7\x9d";   // שלום
    assert(rtl_has_rtl_utf8(he_utf8));
    size_t nb = rtl_shape_reorder_utf8(he_utf8, out, sizeof out);
    assert(nb == strlen(he_utf8));
    assert(!strcmp(out, "\xd7\x9d\xd7\x95\xd7\x9c\xd7\xa9"));   // םולש

    // A foreign TXT2 offset must never lead to a write outside the message.
    uint8_t msg[64] = "MsgStdBn";
    msg[8] = 255; msg[9] = 254; msg[12] = 1;
    memcpy(msg + 32, "TXT2", 4);
    msg[36] = 14; msg[48] = 1; msg[52] = 8;
    memcpy(msg + 56, la, sizeof la);
    rtl_shape_msbt(msg, sizeof msg);
    assert(msg[56] == 0xfb && msg[57] == 0xfe && !msg[58] && !msg[59]);
    msg[52] = 255;
    rtl_shape_msbt(msg, sizeof msg);
    assert(msg[56] == 0xfb);
    puts("rtl_text: OK");
}

static void test_pinyin(void) {
    // 鲈鱼 = luyu, 烤鲈鱼 = kaoluyu, 冰冷 = bingleng, 绿 = lv
    assert(!strcmp(pinyin_of(0x9C88), "lu"));     // 鲈
    assert(!strcmp(pinyin_of(0x9C7C), "yu"));     // 鱼
    assert(!strcmp(pinyin_of(0x70E4), "kao"));    // 烤
    assert(!strcmp(pinyin_of(0x51B0), "bing"));   // 冰
    assert(!strcmp(pinyin_of(0x51B7), "leng"));   // 冷
    assert(!strcmp(pinyin_of(0x7EFF), "lv"));     // 绿
    assert(pinyin_of('A') == NULL);

    const char *luyu = "\xe9\xb2\x88\xe9\xb1\xbc";               // 鲈鱼
    const char *kaoluyu = "\xe7\x83\xa4\xe9\xb2\x88\xe9\xb1\xbc"; // 烤鲈鱼
    const char *lvbaoshi = "\xe7\xbb\xbf\xe5\xae\x9d\xe7\x9f\xb3"; // 绿宝石
    assert(pinyin_has_cjk(luyu));
    assert(!pinyin_has_cjk("Hylian Shield"));

    assert(pinyin_match(luyu, "luyu"));
    assert(pinyin_match(luyu, "lu yu"));
    assert(pinyin_match(luyu, "yu"));
    assert(pinyin_match(luyu, "ly"));
    assert(pinyin_match(luyu, luyu));
    assert(!pinyin_match(luyu, "kao"));

    assert(pinyin_match(kaoluyu, "kaoluyu"));
    assert(pinyin_match(kaoluyu, "kao lu yu"));
    assert(pinyin_match(kaoluyu, "kly"));
    assert(pinyin_match(kaoluyu, "luyu"));

    // ü -> v and u fallback
    assert(pinyin_match(lvbaoshi, "lvbaoshi"));
    assert(pinyin_match(lvbaoshi, "lubaoshi"));
    assert(pinyin_match(lvbaoshi, "l\xc3\xbc""baoshi"));

    puts("pinyin: OK");
}

static void test_save_profile_validation(void) {
    assert(save_profile_is_default(NULL));
    assert(save_profile_is_default(""));
    assert(save_profile_is_default("Default"));
    assert(save_profile_is_default("default"));
    assert(!save_profile_is_default("Run 2"));

    assert(save_profile_name_valid("Run 2"));
    assert(save_profile_name_valid("Test_1.0 (Master)"));
    assert(!save_profile_name_valid(""));
    assert(!save_profile_name_valid("Default"));
    assert(!save_profile_name_valid(" lead"));
    assert(!save_profile_name_valid("trail "));
    assert(!save_profile_name_valid(".hidden"));
    assert(!save_profile_name_valid("dot."));
    assert(!save_profile_name_valid("CON"));
    assert(!save_profile_name_valid("nul.txt"));
    assert(!save_profile_name_valid("COM1"));
    assert(!save_profile_name_valid("bad/name"));
    assert(!save_profile_name_valid("123456789012345678901234567890123")); // 33 chars

    char out[256], active[64];
    assert(save_profile_resolve("C:/Game", "Challenge", out, sizeof out, active, sizeof active) == 1);
    assert(!strcmp(out, "C:/Game/save-profiles/Challenge"));
    assert(!strcmp(active, "Challenge"));

    assert(save_profile_resolve("C:/Game", "Default", out, sizeof out, active, sizeof active) == 0);
    assert(!strcmp(out, "C:/Game/profile"));
    assert(!strcmp(active, "Default"));

    puts("save_profile: OK");
}

int main(void) {
    test_rtl_arabic_shaping_and_bidi();
    test_pinyin();
    test_save_profile_validation();
    return 0;
}
