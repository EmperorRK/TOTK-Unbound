// Synthetic AAMP tests for runtime/ui_light_rig.h. Compile with clang -std=gnu11 -Iruntime.
#include "ui_light_rig.h"
#include <assert.h>
#include <stdio.h>

static void put32(uint8_t *p, uint32_t v) {
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i));
}
static void put16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

// Builds a minimal valid AAMP v2 document with param_root -> DirectionalLight -> dir_main.
static size_t build_aamp(uint8_t out[256], uint32_t enable_val, uint32_t view_val) {
    memset(out, 0, 256);
    // Layout:
    //   0x00..0x2f: header (48B), xml_size=4 ("xml\0") -> root at 0x34
    //   0x34..0x4b: 2 lists (root at 0x34, DirectionalLight at 0x40) -> lists_end = 0x4c
    //   0x4c..0x53: 1 object at 0x4c -> objs_end = 0x54
    //   0x54..0x6b: 3 params (name at 0x54, enable at 0x5c, ViewCoordinate at 0x64) -> params_end = 0x6c
    //   0x6c..0x7b: data pool: 0x6c=enable_val, 0x70=view_val, 0x74="dir_main\0" (padded to 0x80)
    const size_t total = 0x80;
    memcpy(out, "AAMP", 4);
    put32(out + 4, 2);
    put32(out + 8, 3);
    put32(out + 12, (uint32_t)total);
    put32(out + 0x14, 4);    // xml size -> root at 0x34
    put32(out + 0x18, 2);    // 2 lists
    put32(out + 0x1c, 1);    // 1 object
    put32(out + 0x20, 3);    // 3 params

    // root list at 0x34
    put32(out + 0x34, 0xa4f6cb6c);
    put16(out + 0x38, (0x40 - 0x34) / 4);
    put16(out + 0x3a, 1);
    // DirectionalLight list at 0x40
    put32(out + 0x40, 0x7e15fd50);
    put16(out + 0x48, (0x4c - 0x40) / 4);
    put16(out + 0x4a, 1);
    // Object at 0x4c
    put16(out + 0x50, (0x54 - 0x4c) / 4);
    put16(out + 0x52, 3);
    // Param 0 (NAME, type 7) at 0x54 -> 0x74
    put32(out + 0x54, 0x5e237e06);
    put32(out + 0x58, (7u << 24) | ((0x74 - 0x54) / 4));
    // Param 1 (ENABLE, type 0) at 0x5c -> 0x6c
    put32(out + 0x5c, 0xf3a0c832);
    put32(out + 0x60, (0u << 24) | ((0x6c - 0x5c) / 4));
    // Param 2 (VIEW_COORDINATE, type 0) at 0x64 -> 0x70
    put32(out + 0x64, 0x87b7a483);
    put32(out + 0x68, (0u << 24) | ((0x70 - 0x64) / 4));

    put32(out + 0x6c, enable_val);
    put32(out + 0x70, view_val);
    memcpy(out + 0x74, "dir_main", 9);
    return total;
}

int main(void) {
    uint8_t buf[256], orig[256];
    size_t n = build_aamp(buf, 1, 0);
    memcpy(orig, buf, n);

    assert(ui_light_make_view_relative(buf, n) == 1);
    // Shared false literal at 0x70 must remain 0; only the relative offset at 0x68..0x6a changed.
    assert(ui_light_u32(buf + 0x70) == 0);
    assert(ui_light_u32(buf + 0x6c) == 1);
    assert((ui_light_u32(buf + 0x68) & 0xffffffu) == (0x6c - 0x64) / 4);
    int diff = 0;
    for (size_t i = 0; i < n; i++) diff += buf[i] != orig[i];
    assert(diff == 1);
    // Idempotent once camera-relative.
    assert(ui_light_make_view_relative(buf, n) == 0);

    // Disabled dir_main (mod turned off light) is left untouched.
    n = build_aamp(buf, 0, 0);
    memcpy(orig, buf, n);
    assert(ui_light_make_view_relative(buf, n) == -1);
    assert(memcmp(buf, orig, n) == 0);

    // Truncated / bad magic rejected.
    assert(ui_light_make_view_relative(buf, 16) == -1);
    buf[0] = 'X';
    assert(ui_light_make_view_relative(buf, n) == -1);

    puts("ui_light_rig_test: passed");
    return 0;
}
