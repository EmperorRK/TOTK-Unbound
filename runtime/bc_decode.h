#pragma once
// CPU decoders for BC1, BC2 and BC7 (modes 0-7) blocks into 16 RGBA8 texels, following the Khronos Data Format
// Specification. Used by the inventory icon loader for mod textures that are not ASTC or BC3.
#include <stdint.h>
#include <string.h>

static inline void bc1_decode(const uint8_t b[8], uint8_t t[16][4]) {
    const unsigned c0 = b[0] | (unsigned)b[1] << 8, c1 = b[2] | (unsigned)b[3] << 8;
    uint8_t p[4][4];
    for (int k = 0; k < 2; k++) {
        const unsigned v = k ? c1 : c0, r = v >> 11, g = v >> 5 & 63, bl = v & 31;
        p[k][0] = (uint8_t)(r << 3 | r >> 2);
        p[k][1] = (uint8_t)(g << 2 | g >> 4);
        p[k][2] = (uint8_t)(bl << 3 | bl >> 2);
        p[k][3] = 255;
    }
    if (c0 > c1) {
        for (int c = 0; c < 3; c++) {
            p[2][c] = (uint8_t)((2 * p[0][c] + p[1][c] + 1) / 3);
            p[3][c] = (uint8_t)((p[0][c] + 2 * p[1][c] + 1) / 3);
        }
        p[2][3] = p[3][3] = 255;
    } else {
        for (int c = 0; c < 3; c++) p[2][c] = (uint8_t)((p[0][c] + p[1][c]) >> 1), p[3][c] = 0;
        p[2][3] = 255, p[3][3] = 0;
    }
    const uint32_t ci = b[4] | (uint32_t)b[5] << 8 | (uint32_t)b[6] << 16 | (uint32_t)b[7] << 24;
    for (int i = 0; i < 16; i++) memcpy(t[i], p[ci >> (2 * i) & 3], 4);
}

static inline void bc2_decode(const uint8_t b[16], uint8_t t[16][4]) {
    uint8_t p[4][3];
    for (int k = 0; k < 2; k++) {
        const unsigned v = b[8 + 2 * k] | (unsigned)b[9 + 2 * k] << 8, r = v >> 11, g = v >> 5 & 63, bl = v & 31;
        p[k][0] = (uint8_t)(r << 3 | r >> 2);
        p[k][1] = (uint8_t)(g << 2 | g >> 4);
        p[k][2] = (uint8_t)(bl << 3 | bl >> 2);
    }
    for (int c = 0; c < 3; c++) {
        p[2][c] = (uint8_t)((2 * p[0][c] + p[1][c] + 1) / 3);
        p[3][c] = (uint8_t)((p[0][c] + 2 * p[1][c] + 1) / 3);
    }
    const uint32_t ci = b[12] | (uint32_t)b[13] << 8 | (uint32_t)b[14] << 16 | (uint32_t)b[15] << 24;
    for (int i = 0; i < 16; i++) {
        memcpy(t[i], p[ci >> (2 * i) & 3], 3);
        const unsigned a4 = b[i >> 1] >> ((i & 1) * 4) & 0xf;
        t[i][3] = (uint8_t)(a4 << 4 | a4);
    }
}

static inline uint32_t bc7_bits(const uint8_t b[16], int *pos, int n) {
    if (!n) return 0;
    const int p = *pos;
    *pos = p + n;
    const int i = p >> 3, s = p & 7;
    uint32_t v = b[i];
    if (i + 1 < 16) v |= (uint32_t)b[i + 1] << 8;
    if (i + 2 < 16) v |= (uint32_t)b[i + 2] << 16;
    return (v >> s) & ((1u << n) - 1u);
}

static inline void bc7_decode(const uint8_t b[16], uint8_t out[16][4]) {
    // Khronos Data Format Specification §19: 2-subset (1 bit/texel) and 3-subset (2 bits/texel) partition tables.
    static const uint16_t part2[64] = {
        0xcccc, 0x8888, 0xeeee, 0xecc8, 0xc880, 0xfeec, 0xfec8, 0xec80, 0xc800, 0xffec, 0xfe80, 0xe800, 0xffe8, 0xff00,
        0xfff0, 0xf000, 0xf710, 0x008e, 0x7100, 0x08ce, 0x008c, 0x7310, 0x3100, 0x8cce, 0x088c, 0x3110, 0x6666, 0x366c,
        0x17e8, 0x0ff0, 0x718e, 0x399c, 0xaaaa, 0xf0f0, 0x5a5a, 0x33cc, 0x3c3c, 0x55aa, 0x9696, 0xa55a, 0x73ce, 0x13c8,
        0x324c, 0x3bdc, 0x6996, 0xc33c, 0x9966, 0x0660, 0x0272, 0x04e4, 0x4e40, 0x2720, 0xc936, 0x936c, 0x39c6, 0x639c,
        0x9336, 0x9cc6, 0x817e, 0xe718, 0xccf0, 0x0fcc, 0x7744, 0xee22,
    };
    static const uint32_t part3[64] = {
        0xaa685050u, 0x6a5a5040u, 0x5a5a4200u, 0x5450a0a8u, 0xa5a50000u, 0xa0a05050u, 0x5555a0a0u, 0x5a5a5050u,
        0xaa550000u, 0xaa555500u, 0xaaaa5500u, 0x90909090u, 0x94949494u, 0xa4a4a4a4u, 0xa9a59450u, 0x2a0a4250u,
        0xa5945040u, 0x0a425054u, 0xa5a5a500u, 0x55a0a0a0u, 0xa8a85454u, 0x6a6a4040u, 0xa4a45000u, 0x1a1a0500u,
        0x0050a4a4u, 0xaaa59090u, 0x14696914u, 0x69691400u, 0xa08585a0u, 0xaa821414u, 0x50a4a450u, 0x6a5a0200u,
        0xa9a58000u, 0x5090a0a8u, 0xa8a09050u, 0x24242424u, 0x00aa5500u, 0x24924924u, 0x24499224u, 0x50a50a50u,
        0x500aa550u, 0xaaaa4444u, 0x66660000u, 0xa5a0a5a0u, 0x50a050a0u, 0x69286928u, 0x44aaaa44u, 0x66666600u,
        0xaa444444u, 0x54a854a8u, 0x95809580u, 0x96969600u, 0xa85454a8u, 0x80959580u, 0xaa141414u, 0x96960000u,
        0xaaaa1414u, 0xa05050a0u, 0xa0a5a5a0u, 0x96000000u, 0x40804080u, 0xa9a8a9a8u, 0xaaaaaa44u, 0x2a4a5254u,
    };
    static const uint8_t anchor2[64] = {
        15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 2,  8,  2,  2,  8,
        8,  15, 2,  8,  2,  2,  8,  8,  2,  2,  15, 15, 6,  8,  2,  8,  15, 15, 2,  8,  2,  2,
        2,  15, 15, 6,  6,  2,  6,  8,  15, 15, 2,  2,  15, 15, 15, 15, 15, 2,  2,  15,
    };
    static const uint8_t anchor3a[64] = {
        3,  3,  15, 15, 8,  3,  15, 15, 8,  8,  6,  6,  6,  5,  3,  3,  3,  3,  8,  15, 3,  3,
        6,  10, 5,  8,  8,  6,  8,  5,  15, 15, 8,  15, 3,  5,  6,  10, 8,  15, 15, 3,  15, 5,
        15, 15, 15, 15, 3,  15, 5,  5,  5,  8,  5,  10, 5,  10, 8,  13, 15, 12, 3,  3,
    };
    static const uint8_t anchor3b[64] = {
        15, 8,  8,  3,  15, 15, 3,  8,  15, 15, 15, 15, 15, 15, 15, 8,  15, 8,  15, 3,  15, 8,
        15, 8,  3,  15, 6,  10, 15, 15, 10, 8,  15, 3,  15, 10, 10, 8,  9,  10, 6,  15, 8,  15,
        3,  6,  6,  8,  15, 3,  15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 3,  15, 15, 8,
    };
    static const struct { uint8_t ns, pb, rb, isb, cb, ab, epb, spb, ib, ib2; } modes[8] = {
        {3, 4, 0, 0, 4, 0, 1, 0, 3, 0},
        {2, 6, 0, 0, 6, 0, 0, 1, 3, 0},
        {3, 6, 0, 0, 5, 0, 0, 0, 2, 0},
        {2, 6, 0, 0, 7, 0, 1, 0, 2, 0},
        {1, 0, 2, 1, 5, 6, 0, 0, 2, 3},
        {1, 0, 2, 0, 7, 8, 0, 0, 2, 2},
        {1, 0, 0, 0, 7, 7, 1, 0, 4, 0},
        {2, 6, 0, 0, 5, 5, 1, 0, 2, 0},
    };
    static const uint8_t w2[4] = {0, 21, 43, 64};
    static const uint8_t w3[8] = {0, 9, 18, 27, 37, 46, 55, 64};
    static const uint8_t w4[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};
    static const uint8_t *const wtab[5] = {NULL, NULL, w2, w3, w4};

    memset(out, 0, 64);
    if (!b[0]) return;
    int m = 0;
    while (!(b[0] >> m & 1)) m++;
    int pos = m + 1;
    const int ns = modes[m].ns, pb = modes[m].pb, rb = modes[m].rb, isb = modes[m].isb;
    const int cb = modes[m].cb, ab = modes[m].ab, epb = modes[m].epb, spb = modes[m].spb;
    const int ib = modes[m].ib, ib2 = modes[m].ib2;

    const uint32_t part = bc7_bits(b, &pos, pb);
    const uint32_t rot = bc7_bits(b, &pos, rb);
    const uint32_t isel = bc7_bits(b, &pos, isb);

    uint8_t ep[6][4];
    for (int ch = 0; ch < 3; ch++)
        for (int i = 0; i < ns * 2; i++) ep[i][ch] = (uint8_t)bc7_bits(b, &pos, cb);
    for (int i = 0; i < ns * 2; i++) ep[i][3] = ab ? (uint8_t)bc7_bits(b, &pos, ab) : 255;

    const int cb_eff = cb + (epb || spb), ab_eff = ab ? ab + (epb || spb) : 8;
    if (epb) {
        for (int i = 0; i < ns * 2; i++) {
            const uint32_t p = bc7_bits(b, &pos, 1);
            for (int ch = 0; ch < 3; ch++) ep[i][ch] = (uint8_t)(ep[i][ch] << 1 | p);
            if (ab) ep[i][3] = (uint8_t)(ep[i][3] << 1 | p);
        }
    } else if (spb) {
        for (int s = 0; s < ns; s++) {
            const uint32_t p = bc7_bits(b, &pos, 1);
            for (int e = 0; e < 2; e++)
                for (int ch = 0; ch < 3; ch++) ep[s * 2 + e][ch] = (uint8_t)(ep[s * 2 + e][ch] << 1 | p);
        }
    }
    for (int i = 0; i < ns * 2; i++) {
        for (int ch = 0; ch < 3; ch++) ep[i][ch] = (uint8_t)(ep[i][ch] << (8 - cb_eff) | ep[i][ch] >> (2 * cb_eff - 8));
        if (ab) ep[i][3] = (uint8_t)(ep[i][3] << (8 - ab_eff) | ep[i][3] >> (2 * ab_eff - 8));
    }

    uint8_t idx1[16], idx2[16];
    for (int i = 0; i < 16; i++) {
        const int anchor = !i || (ns == 2 && i == anchor2[part]) || (ns == 3 && (i == anchor3a[part] || i == anchor3b[part]));
        idx1[i] = (uint8_t)bc7_bits(b, &pos, ib - anchor);
    }
    if (ib2) {
        for (int i = 0; i < 16; i++) idx2[i] = (uint8_t)bc7_bits(b, &pos, ib2 - !i);
    }

    for (int i = 0; i < 16; i++) {
        const int sub = ns == 1 ? 0 : ns == 2 ? (part2[part] >> i & 1) : (int)(part3[part] >> (2 * i) & 3);
        const uint8_t *e0 = ep[sub * 2], *e1 = ep[sub * 2 + 1];
        const uint8_t wc = ib2 && isel ? wtab[ib2][idx2[i]] : wtab[ib][idx1[i]];
        const uint8_t wa = !ib2 ? wc : isel ? wtab[ib][idx1[i]] : wtab[ib2][idx2[i]];
        uint8_t px[4];
        for (int ch = 0; ch < 3; ch++) px[ch] = (uint8_t)((e0[ch] * (64 - wc) + e1[ch] * wc + 32) >> 6);
        px[3] = (uint8_t)((e0[3] * (64 - wa) + e1[3] * wa + 32) >> 6);
        if (rot) {
            const uint8_t tmp = px[3];
            px[3] = px[rot - 1], px[rot - 1] = tmp;
        }
        memcpy(out[i], px, 4);
    }
}
