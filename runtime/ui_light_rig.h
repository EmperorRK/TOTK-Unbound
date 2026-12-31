// The UI envset's dir_main uses Nintendo's AAMP ViewCoordinate boolean. Exactly the same
// parameter is true in actor_auto_capture. AAMP values are pooled: repoint only the
// parameter's relative offset to the existing true value, NEVER write the shared false.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

static inline uint32_t ui_light_u32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static inline unsigned ui_light_u16(const uint8_t *p) { return p[0] | (unsigned)p[1] << 8; }
static inline int ui_light_span(size_t off, size_t len, size_t n) { return off <= n && len <= n - off; }

// Returns 1 changed, 0 already camera-relative, -1 unsupported/missing/invalid.
// The caller passes ONLY envobj/ui.baglenv from the served inventory environment SARC.
static inline int ui_light_make_view_relative(uint8_t *p, size_t n) {
    enum {
        PARAM_ROOT = 0xa4f6cb6c, DIRECTIONAL_LIGHT = 0x7e15fd50,
        NAME = 0x5e237e06, ENABLE = 0xf3a0c832, VIEW_COORDINATE = 0x87b7a483
    };
    if (!p || n < 0x30 || memcmp(p, "AAMP", 4) || ui_light_u32(p + 4) != 2 ||
        ui_light_u32(p + 8) != 3 || ui_light_u32(p + 12) != n) return -1;
    size_t root = 0x30ull + ui_light_u32(p + 0x14), nl = ui_light_u32(p + 0x18),
           no = ui_light_u32(p + 0x1c), np = ui_light_u32(p + 0x20);
    if (!nl || !ui_light_span(root, nl * 12ull, n)) return -1;
    size_t lists_end = root + nl * 12ull;
    if (!ui_light_span(lists_end, no * 8ull, n)) return -1;
    size_t objs_end = lists_end + no * 8ull;
    if (!ui_light_span(objs_end, np * 8ull, n)) return -1;
    size_t params_end = objs_end + np * 8ull;
    if (ui_light_u32(p + root) != PARAM_ROOT) return -1;
    size_t first = root + 4ull * ui_light_u16(p + root + 4), count = ui_light_u16(p + root + 6);
    if (first < root + 12 || !ui_light_span(first, count * 12ull, lists_end)) return -1;
    size_t chosen = SIZE_MAX, true_value = SIZE_MAX;
    for (size_t j = 0; j < count; j++) {
        size_t l = first + 12 * j;
        if (ui_light_u32(p + l) != DIRECTIONAL_LIGHT) continue;
        size_t ostart = l + 4ull * ui_light_u16(p + l + 8), oc = ui_light_u16(p + l + 10);
        if (ostart < lists_end || !ui_light_span(ostart, oc * 8ull, objs_end)) return -1;
        for (size_t k = 0; k < oc; k++) {
            size_t o = ostart + 8 * k, ps = o + 4ull * ui_light_u16(p + o + 4), pc = ui_light_u16(p + o + 6);
            if (ps < objs_end || !ui_light_span(ps, pc * 8ull, params_end)) return -1;
            size_t name = SIZE_MAX, enable = SIZE_MAX, view = SIZE_MAX, view_data = SIZE_MAX;
            for (size_t i = 0; i < pc; i++) {
                size_t a = ps + 8 * i;
                uint32_t key = ui_light_u32(p + a), val = ui_light_u32(p + a + 4);
                if (key != NAME && key != ENABLE && key != VIEW_COORDINATE) continue;
                size_t d = a + 4ull * (val & 0xffffffu);
                if (d < params_end || !ui_light_span(d, 4, n)) return -1;
                if (key == NAME) {
                    if (val >> 24 != 7 || name != SIZE_MAX || !memchr(p + d, 0, n - d)) return -1;
                    name = d;
                } else {
                    if (val >> 24 != 0 || ui_light_u32(p + d) > 1) return -1;
                    if (key == ENABLE) { if (enable != SIZE_MAX) return -1; enable = d; }
                    else { if (view != SIZE_MAX) return -1; view = a; view_data = d; }
                }
            }
            if (name == SIZE_MAX || strcmp((const char *)p + name, "dir_main")) continue;
            if (chosen != SIZE_MAX || enable == SIZE_MAX || view == SIZE_MAX) return -1;
            chosen = view;
            if (ui_light_u32(p + view_data) == 1) return 0;
            if (ui_light_u32(p + enable) != 1) return -1;  // don't turn on a light deliberately disabled by a mod
            true_value = enable;
        }
    }
    if (chosen == SIZE_MAX || true_value == SIZE_MAX || true_value < chosen ||
        (true_value - chosen) % 4 || (true_value - chosen) / 4 > 0xffffffu) return -1;
    uint32_t rel = (uint32_t)((true_value - chosen) / 4);
    p[chosen + 4] = (uint8_t)rel;
    p[chosen + 5] = (uint8_t)(rel >> 8);
    p[chosen + 6] = (uint8_t)(rel >> 16);
    return 1;
}
