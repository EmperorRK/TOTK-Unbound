// Baseline JPEG encoder (jpeg_enc.h). Each 16x16 MCU becomes four 8x8 luma blocks and one block each of Cb and Cr
// averaged over 2x2 pixels; a block goes through the 8x8 DCT as two matrix products, is divided by the quantisation
// table and Huffman coded with the Annex K tables. Pixels past the right and bottom edges repeat the last column and row.
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "jpeg_enc.h"

static const uint8_t zigzag[64] = {0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,
                                   12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6,  7,  14, 21, 28,
                                   35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
                                   58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

// T.81 Table K.1 and K.2, natural (row-major) order
static const uint8_t q_luma[64] = {16, 11, 10, 16, 24,  40,  51,  61,  12, 12, 14, 19, 26,  58,  60,  55,
                                   14, 13, 16, 24, 40,  57,  69,  56,  14, 17, 22, 29, 51,  87,  80,  62,
                                   18, 22, 37, 56, 68,  109, 103, 77,  24, 35, 55, 64, 81,  104, 113, 92,
                                   49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99};
static const uint8_t q_chroma[64] = {17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99,
                                     24, 26, 56, 99, 99, 99, 99, 99, 47, 66, 99, 99, 99, 99, 99, 99,
                                     99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
                                     99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99};

// T.81 Tables K.3 to K.6: code counts per length 1..16, then the symbols in code order
static const uint8_t dc_l_bits[16] = {0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0};
static const uint8_t dc_c_bits[16] = {0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0};
static const uint8_t dc_vals[12] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
static const uint8_t ac_l_bits[16] = {0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d};
static const uint8_t ac_l_vals[162] = {
    0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32, 0x81,
    0x91, 0xa1, 0x08, 0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0, 0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16, 0x17, 0x18,
    0x19, 0x1a, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48,
    0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74, 0x75,
    0x76, 0x77, 0x78, 0x79, 0x7a, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99,
    0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3,
    0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2, 0xe3, 0xe4, 0xe5,
    0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa};
static const uint8_t ac_c_bits[16] = {0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77};
static const uint8_t ac_c_vals[162] = {
    0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13, 0x22, 0x32, 0x81, 0x08,
    0x14, 0x42, 0x91, 0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52, 0xf0, 0x15, 0x62, 0x72, 0xd1, 0x0a, 0x16, 0x24, 0x34, 0xe1, 0x25,
    0xf1, 0x17, 0x18, 0x19, 0x1a, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47,
    0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74,
    0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97,
    0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba,
    0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe2, 0xe3, 0xe4,
    0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa};

typedef struct { uint16_t code[256]; uint8_t len[256]; } Huff;

static void huff_build(Huff *h, const uint8_t bits[16], const uint8_t *vals) {
    memset(h, 0, sizeof *h);
    unsigned code = 0, k = 0;
    for (int l = 1; l <= 16; l++) {
        for (int i = 0; i < bits[l - 1]; i++, k++) h->code[vals[k]] = (uint16_t)code++, h->len[vals[k]] = (uint8_t)l;
        code <<= 1;
    }
}

typedef struct {
    uint8_t *p;
    size_t n, cap;
    int fail;
    uint32_t acc;   // bits waiting, high-aligned in the low nb bits
    int nb;
} Out;

static void out_byte(Out *o, uint8_t b) {
    if (o->n == o->cap) {
        size_t cap = o->cap ? o->cap * 2 : 65536;
        uint8_t *p = realloc(o->p, cap);
        if (!p) { o->fail = 1; return; }
        o->p = p, o->cap = cap;
    }
    o->p[o->n++] = b;
}

static void out_bytes(Out *o, const uint8_t *b, size_t n) {
    for (size_t i = 0; i < n && !o->fail; i++) out_byte(o, b[i]);
}

static void out_bits(Out *o, uint32_t v, int n) {   // entropy-coded data: a 0xFF byte is followed by a stuffed 0x00
    o->acc = o->acc << n | (v & ((1u << n) - 1));
    o->nb += n;
    while (o->nb >= 8) {
        uint8_t b = (uint8_t)(o->acc >> (o->nb - 8));
        out_byte(o, b);
        if (b == 0xFF) out_byte(o, 0);
        o->nb -= 8;
    }
}

static void marker(Out *o, uint8_t m, uint16_t len) {   // len counts itself, not the marker
    uint8_t h[4] = {0xFF, m, (uint8_t)(len >> 8), (uint8_t)len};
    out_bytes(o, h, len ? 4 : 2);
}

static float dct_m[8][8];   // dct_m[u][x] = C(u)/2 cos((2x+1)u pi/16)
static float dct_mt[8][8];  // the same turned: dct_mt[x][u]

static void dct_init(void) {   // any thread: each writes the same values, [0][0] (the flag) last
    if (__atomic_load_n((const volatile uint32_t *)(const void *)&dct_m[0][0], __ATOMIC_ACQUIRE)) return;
    for (int i = 63; i >= 0; i--) {
        int u = i / 8, x = i % 8;
        float v = (float)((u ? 0.5 : 0.5 / sqrt(2.0)) * cos((2 * x + 1) * u * 3.14159265358979323846 / 16.0));
        uint32_t bits;
        memcpy(&bits, &v, 4);
        __atomic_store_n((volatile uint32_t *)(void *)&dct_mt[x][u], bits, __ATOMIC_RELAXED);
        __atomic_store_n((volatile uint32_t *)(void *)&dct_m[u][x], bits, __ATOMIC_RELEASE);
    }
}

// Eight lanes at once; the compiler splits them where the CPU has narrower registers.
typedef float V8 __attribute__((vector_size(32), aligned(4), may_alias));
typedef int32_t V8i __attribute__((vector_size(32), aligned(4), may_alias));

// in: 64 level-shifted samples; q: the divisors in natural order; out: the quantised coefficients in natural order.
static void fdct_quant(const float in[64], const float qinv[64], int out[64]) {
    const V8 *row = (const V8 *)in, *scale = (const V8 *)qinv;
    float t[64];
    for (int v = 0; v < 8; v++) {   // columns: t[v][x] = sum_y in[y][x] m[v][y]
        V8 s = row[0] * dct_m[v][0];
        for (int y = 1; y < 8; y++) s += row[y] * dct_m[v][y];
        *(V8 *)&t[v * 8] = s;
    }
    for (int v = 0; v < 8; v++) {   // rows: F[v][u] = sum_x t[v][x] m[u][x]
        V8 s = t[v * 8] * *(const V8 *)dct_mt[0];
        for (int x = 1; x < 8; x++) s += t[v * 8 + x] * *(const V8 *)dct_mt[x];
        s *= scale[v];
        // to the nearest: half a step away from zero, then cut
        V8 half = (V8)(((V8i)s & INT32_MIN) | 0x3F000000);
        *(V8i *)&out[v * 8] = __builtin_convertvector(s + half, V8i);
    }
}

// 16x16 pixels to four luma blocks and the two halved chroma blocks.
static void mcu_ycc(const uint8_t *px, size_t stride, float yb[4][64], float cb[64], float cr[64]) {
    memset(cb, 0, 64 * sizeof *cb), memset(cr, 0, 64 * sizeof *cr);
    for (int y = 0; y < 16; y++, px += stride)
        for (int side = 0; side < 2; side++) {
            V8i p;
            memcpy(&p, px + side * 32, sizeof p);
            V8 r = __builtin_convertvector(p & 255, V8), g = __builtin_convertvector((p >> 8) & 255, V8),
               b = __builtin_convertvector((p >> 16) & 255, V8);
            *(V8 *)&yb[(y >> 3) * 2 + side][(y & 7) * 8] = 0.299f * r + 0.587f * g + 0.114f * b - 128.0f;
            V8 u = 0.25f * (-0.168736f * r - 0.331264f * g + 0.5f * b), v = 0.25f * (0.5f * r - 0.418688f * g - 0.081312f * b);
            float *cu = cb + (y >> 1) * 8 + side * 4, *cv = cr + (y >> 1) * 8 + side * 4;
            for (int i = 0; i < 4; i++) cu[i] += u[2 * i] + u[2 * i + 1], cv[i] += v[2 * i] + v[2 * i + 1];
        }
}

static int bit_len(int v) {
    int n = 0;
    for (unsigned a = (unsigned)(v < 0 ? -v : v); a; a >>= 1) n++;
    return n;
}

static void put_value(Out *o, int v, int n) {   // the n low bits of v, of v - 1 when negative (T.81 F.1.2.1)
    if (n) out_bits(o, (uint32_t)(v < 0 ? v - 1 : v), n);
}

static void encode_block(Out *o, const int c[64], int *dc_prev, const Huff *dc, const Huff *ac) {
    int d = c[0] - *dc_prev;
    *dc_prev = c[0];
    int n = bit_len(d);
    out_bits(o, dc->code[n], dc->len[n]);
    put_value(o, d, n);
    int run = 0;
    for (int k = 1; k < 64; k++) {
        int v = c[zigzag[k]];
        if (!v) { run++; continue; }
        while (run > 15) out_bits(o, ac->code[0xF0], ac->len[0xF0]), run -= 16;   // ZRL
        n = bit_len(v);
        int sym = run << 4 | n;
        out_bits(o, ac->code[sym], ac->len[sym]);
        put_value(o, v, n);
        run = 0;
    }
    if (run) out_bits(o, ac->code[0], ac->len[0]);   // EOB
}

static void scale_q(const uint8_t base[64], int quality, uint8_t q[64]) {
    int s = quality < 50 ? 5000 / quality : 200 - quality * 2;
    for (int i = 0; i < 64; i++) {
        int v = (base[i] * s + 50) / 100;
        q[i] = (uint8_t)(v < 1 ? 1 : v > 255 ? 255 : v);
    }
}

size_t jpeg_encode_rgba(const uint8_t *rgba, int w, int h, size_t stride, int quality, uint8_t **out) {
    *out = NULL;
    if (!rgba || w <= 0 || h <= 0 || w > 65535 || h > 65535) return 0;
    if (quality < 1) quality = 1;
    if (quality > 100) quality = 100;
    dct_init();
    uint8_t ql[64], qc[64];
    scale_q(q_luma, quality, ql);
    scale_q(q_chroma, quality, qc);
    float qinv_l[64], qinv_c[64];
    for (int i = 0; i < 64; i++) qinv_l[i] = 1.0f / ql[i], qinv_c[i] = 1.0f / qc[i];
    Huff hdl, hdc, hal, hac;
    huff_build(&hdl, dc_l_bits, dc_vals);
    huff_build(&hdc, dc_c_bits, dc_vals);
    huff_build(&hal, ac_l_bits, ac_l_vals);
    huff_build(&hac, ac_c_bits, ac_c_vals);

    Out o = {0};
    marker(&o, 0xD8, 0);
    static const uint8_t jfif[14] = {'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0};
    marker(&o, 0xE0, 16);
    out_bytes(&o, jfif, sizeof jfif);
    marker(&o, 0xDB, 2 + 2 * 65);
    out_byte(&o, 0);
    for (int k = 0; k < 64; k++) out_byte(&o, ql[zigzag[k]]);
    out_byte(&o, 1);
    for (int k = 0; k < 64; k++) out_byte(&o, qc[zigzag[k]]);
    const uint8_t sof[15] = {8, (uint8_t)(h >> 8), (uint8_t)h, (uint8_t)(w >> 8), (uint8_t)w, 3,
                             1, 0x22, 0, 2, 0x11, 1, 3, 0x11, 1};
    marker(&o, 0xC0, 2 + sizeof sof);
    out_bytes(&o, sof, sizeof sof);
    marker(&o, 0xC4, 2 + 4 * 17 + 12 + 162 + 12 + 162);
    const struct { uint8_t cls; const uint8_t *bits, *vals; int n; } dht[4] = {
        {0x00, dc_l_bits, dc_vals, 12}, {0x10, ac_l_bits, ac_l_vals, 162},
        {0x01, dc_c_bits, dc_vals, 12}, {0x11, ac_c_bits, ac_c_vals, 162}};
    for (int i = 0; i < 4; i++) {
        out_byte(&o, dht[i].cls);
        out_bytes(&o, dht[i].bits, 16);
        out_bytes(&o, dht[i].vals, (size_t)dht[i].n);
    }
    static const uint8_t sos[10] = {3, 1, 0x00, 2, 0x11, 3, 0x11, 0, 63, 0};
    marker(&o, 0xDA, 2 + sizeof sos);
    out_bytes(&o, sos, sizeof sos);

    int dc_y = 0, dc_cb = 0, dc_cr = 0;
    float yb[4][64], cb[64], cr[64];
    int coef[64];
    uint8_t edge[16 * 64];
    for (int my = 0; my < h && !o.fail; my += 16)
        for (int mx = 0; mx < w && !o.fail; mx += 16) {
            const uint8_t *px = rgba + (size_t)my * stride + (size_t)mx * 4;
            size_t px_stride = stride;
            if (mx + 16 > w || my + 16 > h) {   // past the edge: the last column and row again
                for (int y = 0; y < 16; y++) {
                    const uint8_t *row = rgba + (size_t)(my + y < h ? my + y : h - 1) * stride;
                    for (int x = 0; x < 16; x++) memcpy(edge + y * 64 + x * 4, row + (size_t)(mx + x < w ? mx + x : w - 1) * 4, 4);
                }
                px = edge, px_stride = 64;
            }
            mcu_ycc(px, px_stride, yb, cb, cr);
            for (int i = 0; i < 4; i++) {
                fdct_quant(yb[i], qinv_l, coef);
                encode_block(&o, coef, &dc_y, &hdl, &hal);
            }
            fdct_quant(cb, qinv_c, coef);
            encode_block(&o, coef, &dc_cb, &hdc, &hac);
            fdct_quant(cr, qinv_c, coef);
            encode_block(&o, coef, &dc_cr, &hdc, &hac);
        }
    if (o.nb) out_bits(&o, 0x7F, 8 - o.nb);   // pad the last byte with 1 bits
    marker(&o, 0xD9, 0);
    if (o.fail) {
        free(o.p);
        return 0;
    }
    uint8_t *fit = realloc(o.p, o.n);   // the recorder keeps thousands of these: give the spare room back
    *out = fit ? fit : o.p;
    return o.n;
}
