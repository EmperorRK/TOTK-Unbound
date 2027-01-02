// The files (1.2.1 and 1.4.3 alike):
// - Font/Font[_<locale>].Nin_NX_NVN.bfarc.zs, a SARC with the fonts under scft/. They are BFTTF images: the font's own
//   bytes behind a key (ov_system.c ov_bfttf_size reads the same format for the console's shared fonts).
// - UI/LayoutArchive/Common.Product.<n>.Nin_NX_NVN.blarc.zs, a SARC whose timg/__Combined.bntx holds every texture of
//   the common layouts. The signs are square, 72 pixels on 1.2.1 and 108 on 1.4.3: BC4 with the coverage in its one channel, or ASTC 4x4.
#include "ui_art.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fs.h"
#include "gamefile.h"
#include "host.h"
#include "mods.h"
#include "tex.h"

int sarc_member(const uint8_t *p, size_t n, const char *name, size_t *at, size_t *size);   // camera_speed.c
uint64_t ov_bfttf_size(const uint8_t *p, uint64_t len);                                    // ov_system.c

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

uint8_t *ui_art_font(int which, size_t *n) {
    static const struct { const char *locale, *archive, *font[2]; } fonts[] = {
        {"CNzh", "Font/Font_CNzh.Nin_NX_NVN.bfarc.zs", {"scft/DFP_GB_H3.bfttf", "scft/DFP_GB_H5.bfttf"}},
        {"TWzh", "Font/Font_TWzh.Nin_NX_NVN.bfarc.zs", {"scft/DFT_B5.bfttf", "scft/DFT_B9.bfttf"}},
        {"KRko", "Font/Font_KRko.Nin_NX_NVN.bfarc.zs", {"scft/AsiaKDREAM4R.bfttf", "scft/AsiaKDREAM7R.bfttf"}},
        {"", "Font/Font.Nin_NX_NVN.bfarc.zs",
         {"scft/ninP_RodinNTLG-M_DH_003_subset.bfotf", "scft/ninP_RodinNTLG-B_DH_003_subset.bfotf"}}};
    const char *locale = mods_mals_locale();
    int k = 0;
    while (*fonts[k].locale && strcmp(fonts[k].locale, locale)) k++;
    const char *font = which == UI_FONT_GAME_OVER ? "scft/Nin-ZeldaGlyphs-v2-Deco.bfotf" : fonts[k].font[which];
    size_t len = 0, at = 0, size = 0;
    uint8_t *sarc = romfs_read_plain(fonts[k].archive, &len), *out = NULL;
    if (sarc && sarc_member(sarc, len, font, &at, &size) && (*n = ov_bfttf_size(sarc + at, size)) &&
        (out = malloc(size))) {
        const uint8_t *p = sarc + at;
        const uint32_t key = be32(p) ^ 0x7f9a0218u;
        for (size_t i = 8; i < size; i++) out[i - 8] = p[i] ^ (uint8_t)(key >> (24 - 8 * (i & 3)));
    }
    if (!out) rt_log("ui art: no font %s in %s", font, fonts[k].archive);
    free(sarc);
    return out;
}

// One BC4 block: 16 values of one channel, as BC3 keeps its alpha.
static void bc4(const uint8_t b[8], uint8_t out[16]) {
    uint8_t v[8] = {b[0], b[1]};
    const int six = b[0] <= b[1], steps = six ? 5 : 7;
    for (int i = 1; i < steps; i++) v[i + 1] = (uint8_t)(((steps - i) * b[0] + i * b[1] + steps / 2) / steps);
    if (six) v[6] = 0, v[7] = 255;
    uint64_t bits = 0;
    for (int i = 0; i < 6; i++) bits |= (uint64_t)b[2 + i] << 8 * i;
    for (int i = 0; i < 16; i++) out[i] = v[bits >> 3 * i & 7];
}

// One sign of side pixels, smoothly brought to UI_SIGN.
static void fit(const uint8_t *in, uint32_t side, uint8_t *out) {
    for (int y = 0; y < UI_SIGN; y++)
        for (int x = 0; x < UI_SIGN; x++) {
            const float most = side - 1, k = (float)side / UI_SIGN;
            const float u = fminf(fmaxf((x + .5f) * k - .5f, 0), most), v = fminf(fmaxf((y + .5f) * k - .5f, 0), most);
            const uint32_t x0 = (uint32_t)u, y0 = (uint32_t)v, x1 = x0 + 1 < side ? x0 + 1 : x0, y1 = y0 + 1 < side ? y0 + 1 : y0;
            const float a = u - x0, b = v - y0;
            out[y * UI_SIGN + x] = (uint8_t)((in[y0 * side + x0] * (1 - a) + in[y0 * side + x1] * a) * (1 - b) +
                                             (in[y1 * side + x0] * (1 - a) + in[y1 * side + x1] * a) * b + .5f);
        }
}

enum { SIDE_MAX = 256 };

// h: the texture's BRTI header in the BNTX at file.
static int sign(const uint8_t *file, size_t n, const uint8_t *h, uint8_t *out) {
    const uint32_t format = u32le(h + 0x1c) >> 8, th = u32le(h + 0x34) & 7, mips = u32le(h + 0x70), side = u32le(h + 0x24);
    const uint32_t bytes = format == 0x1d ? 8 : format == 0x1e || format == 0x2d ? 16 : 0;
    if (!bytes || !side || side > SIDE_MAX || side % 4 || u32le(h + 0x28) != side || th > 4 || mips > n - 8) return 0;
    const uint32_t data = u32le(file + mips), blocks = side / 4;
    uint8_t *whole = malloc((size_t)side * side);
    if (!whole) return 0;
    for (uint32_t y = 0; y < blocks; y++)
        for (uint32_t x = 0; x < blocks; x++) {
            const uint64_t at = data + nvn_bl_offset(x * bytes, y, 0, blocks * bytes, blocks, th, 0);
            uint8_t rgba[64], a[16];
            if (at > n - bytes) {
                free(whole);
                return 0;
            }
            if (bytes == 8) bc4(file + at, a);
            else if (format == 0x1e) bc4(file + at + 8, a);   // the light first, then how solid it is
            else {
                if (!astc_decode_block(file + at, 4, 4, true, rgba)) memset(rgba, 0, sizeof rgba);
                for (int i = 0; i < 16; i++) a[i] = rgba[4 * i + 3];
            }
            for (int i = 0; i < 16; i++) whole[(y * 4 + i / 4) * side + x * 4 + i % 4] = a[i];
        }
    fit(whole, side, out);
    free(whole);
    return 1;
}

int ui_art_signs(const char *const *names, int count, uint8_t *out) {
    memset(out, 0, (size_t)count * UI_SIGN * UI_SIGN);
    size_t len = 0, at = 0, n = 0;
    const char *rel = romfs_find("UI/LayoutArchive/Common.Product.", ".Nin_NX_NVN.blarc.zs");
    uint8_t *sarc = rel ? romfs_read_plain(rel, &len) : NULL;
    int found = 0;
    if (sarc && sarc_member(sarc, len, "timg/__Combined.bntx", &at, &n) && n > 0x30 && !memcmp(sarc + at, "BNTX", 4)) {
        const uint8_t *file = sarc + at;
        const uint32_t textures = u32le(file + 0x24), table = u32le(file + 0x28);
        for (uint32_t i = 0; i < textures && table + 8ull * i <= n - 8; i++) {
            const uint32_t header = u32le(file + table + 8 * i);
            if (header > n - 0x78 || memcmp(file + header, "BRTI", 4)) break;
            const uint32_t text = u32le(file + header + 0x60);
            if (text > n - 2) continue;
            const size_t length = file[text] | file[text + 1] << 8;
            if (length > n - 2 - text) continue;
            const char *name = (const char *)file + text + 2, *end = memchr(name, '^', length);
            const size_t stem = end ? (size_t)(end - name) : length;
            for (int k = 0; k < count; k++)
                if (strlen(names[k]) == stem && !memcmp(names[k], name, stem))
                    found += sign(file, n, file + header, out + (size_t)k * UI_SIGN * UI_SIGN);
        }
    }
    free(sarc);
    rt_log("ui art: %d of %d signs from %s", found, count, rel ? rel : "nothing");
    return found;
}

// One square RGBA texture from the common layout archive (BC4, BC5 or ASTC 4x4, including non-multiple-of-4 sizes like
// 146 or 150 px), alpha-weighted bilinear scaled to size x size.
enum { RGBA_SIDE_MAX = 1024 };
static void fit_rgba(const uint8_t *in, uint32_t side, uint8_t *out, int size) {
    const float k = (float)side / size, most = side - 1.001f;
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++) {
            const float u = fminf(fmaxf((x + .5f) * k - .5f, 0), most), v = fminf(fmaxf((y + .5f) * k - .5f, 0), most);
            const uint32_t x0 = (uint32_t)u, y0 = (uint32_t)v, x1 = x0 + 1 < side ? x0 + 1 : x0, y1 = y0 + 1 < side ? y0 + 1 : y0;
            const float fx = u - x0, fy = v - y0, w[4] = {(1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy};
            const uint8_t *p[4] = {in + (y0 * side + x0) * 4, in + (y0 * side + x1) * 4, in + (y1 * side + x0) * 4, in + (y1 * side + x1) * 4};
            float rgb[3] = {0}, a = 0;
            for (int c = 0; c < 4; c++) {
                const float wa = w[c] * p[c][3];
                a += wa;
                for (int i = 0; i < 3; i++) rgb[i] += wa * p[c][i];
            }
            uint8_t *dst = out + ((size_t)y * size + x) * 4;
            for (int i = 0; i < 3; i++) dst[i] = a > 0 ? (uint8_t)(rgb[i] / a + .5f) : 0;
            dst[3] = (uint8_t)(a + .5f);
        }
}
static int decode_rgba(const uint8_t *file, size_t n, const uint8_t *h, uint8_t *out, int size) {
    const uint32_t format = u32le(h + 0x1c) >> 8, th = u32le(h + 0x34) & 7, mips = u32le(h + 0x70), side = u32le(h + 0x24);
    const uint32_t bytes = format == 0x1d ? 8 : format == 0x1e || format == 0x2d ? 16 : 0;
    if (!bytes || !side || side > RGBA_SIDE_MAX || u32le(h + 0x28) != side || th > 4 || mips > n - 8) return 0;
    const uint32_t data = u32le(file + mips), blocks = (side + 3) / 4;
    uint8_t *whole = malloc((size_t)side * side * 4);
    if (!whole) return 0;
    for (uint32_t y = 0; y < blocks; y++)
        for (uint32_t x = 0; x < blocks; x++) {
            const uint64_t at = data + nvn_bl_offset(x * bytes, y, 0, blocks * bytes, blocks, th, 0);
            uint8_t rgba[64], ch0[16], ch1[16];
            if (at > n - bytes) {
                free(whole);
                return 0;
            }
            if (format == 0x1d) {
                bc4(file + at, ch0);
                for (int i = 0; i < 16; i++) rgba[4 * i] = rgba[4 * i + 1] = rgba[4 * i + 2] = 255, rgba[4 * i + 3] = ch0[i];
            } else if (format == 0x1e) {
                bc4(file + at, ch0), bc4(file + at + 8, ch1);
                for (int i = 0; i < 16; i++) rgba[4 * i] = rgba[4 * i + 1] = rgba[4 * i + 2] = ch0[i], rgba[4 * i + 3] = ch1[i];
            } else if (!astc_decode_block(file + at, 4, 4, (h[0x1c] & 0xff) == 6, rgba)) memset(rgba, 0, sizeof rgba);
            for (int r = 0; r < 4 && y * 4 + r < side; r++) {
                const uint32_t across = side - x * 4 < 4 ? side - x * 4 : 4;
                memcpy(whole + ((size_t)(y * 4 + r) * side + x * 4) * 4, rgba + r * 16, across * 4);
            }
        }
    fit_rgba(whole, side, out, size);
    free(whole);
    return 1;
}

int ui_art_rgba(const char *const *names, int count, uint8_t *out, int size) {
    const size_t stride = (size_t)size * size * 4;
    memset(out, 0, (size_t)count * stride);
    size_t len = 0, at = 0, n = 0;
    const char *rel = romfs_find("UI/LayoutArchive/Common.Product.", ".Nin_NX_NVN.blarc.zs");
    uint8_t *sarc = rel ? romfs_read_plain(rel, &len) : NULL;
    int found = 0;
    if (sarc && sarc_member(sarc, len, "timg/__Combined.bntx", &at, &n) && n > 0x30 && !memcmp(sarc + at, "BNTX", 4)) {
        const uint8_t *file = sarc + at;
        const uint32_t textures = u32le(file + 0x24), table = u32le(file + 0x28);
        for (uint32_t i = 0; i < textures && table + 8ull * i <= n - 8; i++) {
            const uint32_t header = u32le(file + table + 8 * i);
            if (header > n - 0x78 || memcmp(file + header, "BRTI", 4)) break;
            const uint32_t text = u32le(file + header + 0x60);
            if (text > n - 2) continue;
            const size_t length = file[text] | file[text + 1] << 8;
            if (length > n - 2 - text) continue;
            const char *name = (const char *)file + text + 2, *end = memchr(name, '^', length);
            const size_t stem = end ? (size_t)(end - name) : length;
            for (int k = 0; k < count; k++)
                if (strlen(names[k]) == stem && !memcmp(names[k], name, stem))
                    found += decode_rgba(file, n, file + header, out + (size_t)k * stride, size);
        }
    }
    free(sarc);
    rt_log("ui art: %d of %d rgba textures from %s", found, count, rel ? rel : "nothing");
    return found;
}
