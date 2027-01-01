// Standalone unit test for runtime/bc_decode.h (BC1 to BC4, and all 8 BC7 modes).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bc_decode.h"

static int failures;

static void check_px(const char *label, const uint8_t got[4], uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (got[0] != r || got[1] != g || got[2] != b || got[3] != a) {
        fprintf(stderr, "FAIL %s: got (%u,%u,%u,%u), want (%u,%u,%u,%u)\n",
                label, got[0], got[1], got[2], got[3], r, g, b, a);
        failures++;
    }
}

static void put_bits(uint8_t b[16], int *pos, uint32_t v, int n) {
    for (int i = 0; i < n; i++) {
        const int p = (*pos)++;
        if (v >> i & 1) b[p >> 3] |= (uint8_t)(1u << (p & 7));
    }
}

static void test_bc1(void) {
    // 4-color mode: c0 = 0xf800 (red 255,0,0), c1 = 0x001f (blue 0,0,255); indices 0,1,2,3 repeated.
    const uint8_t opaque[8] = {0x00, 0xf8, 0x1f, 0x00, 0xe4, 0xe4, 0xe4, 0xe4};
    uint8_t out[16][4];
    bc1_decode(opaque, out);
    check_px("bc1 opaque 0", out[0], 255, 0, 0, 255);
    check_px("bc1 opaque 1", out[1], 0, 0, 255, 255);
    check_px("bc1 opaque 2", out[2], 170, 0, 85, 255);
    check_px("bc1 opaque 3", out[3], 85, 0, 170, 255);

    // 3-color + transparent mode: c0 = 0x001f <= c1 = 0xf800.
    const uint8_t alpha[8] = {0x1f, 0x00, 0x00, 0xf8, 0xe4, 0xe4, 0xe4, 0xe4};
    bc1_decode(alpha, out);
    check_px("bc1 alpha 0", out[0], 0, 0, 255, 255);
    check_px("bc1 alpha 1", out[1], 255, 0, 0, 255);
    check_px("bc1 alpha 2", out[2], 127, 0, 127, 255);
    check_px("bc1 alpha 3", out[3], 0, 0, 0, 0);
}

static void test_bc2(void) {
    // Explicit 4-bit alpha: texel 0 = 0x0 (0), texel 1 = 0xf (255), texel 2 = 0x8 (136), texel 3 = 0x5 (85).
    const uint8_t blk[16] = {
        0xf0, 0x58, 0, 0, 0, 0, 0, 0,
        0x00, 0xf8, 0x1f, 0x00, 0xe4, 0, 0, 0,
    };
    uint8_t out[16][4];
    bc2_decode(blk, out);
    check_px("bc2 0", out[0], 255, 0, 0, 0);
    check_px("bc2 1", out[1], 0, 0, 255, 255);
    check_px("bc2 2", out[2], 170, 0, 85, 136);
    check_px("bc2 3", out[3], 85, 0, 170, 85);
}

static void test_bc4_and_bc3(void) {
    // Texel i has number i % 8: both ends, then the steps between them.
    uint8_t blk[16] = {240, 30, 0, 0, 0, 0, 0, 0, 0x00, 0xf8, 0x1f, 0x00, 0xe4, 0, 0, 0};
    int pos = 16;
    for (int i = 0; i < 16; i++) put_bits(blk, &pos, (uint32_t)i & 7, 3);
    static const uint8_t six_steps[8] = {240, 30, 210, 180, 150, 120, 90, 60}, four_steps[8] = {30, 240, 72, 114, 156, 198, 0, 255};
    uint8_t value[16], out[16][4], end[2][3];
    int place[16];
    for (int order = 0; order < 2; order++) {
        if (order) blk[0] = 30, blk[1] = 240;
        const uint8_t *want = order ? four_steps : six_steps;
        bc4_decode(blk, value);
        bc3_decode(blk, out);
        static const uint8_t color[4][3] = {{255, 0, 0}, {0, 0, 255}, {170, 0, 85}, {85, 0, 170}};
        for (int i = 0; i < 16; i++) {
            const uint8_t *c = color[i < 4 ? i : 0];
            check_px("bc4", (uint8_t[4]){value[i]}, want[i & 7], 0, 0, 0);
            check_px("bc3", out[i], c[0], c[1], c[2], want[i & 7]);
        }
    }
    blk[8] = blk[9] = 0, blk[10] = 0xff, blk[11] = 0xff;   // BC3 knows no hole, whatever the order of the ends
    bc3_decode(blk, out);
    check_px("bc3 ends the other way round", out[3], 170, 170, 170, 114);
    bc_color_line(blk + 8, end, place);
    check_px("bc line", (uint8_t[4]){end[0][0], end[1][0], end[1][1], end[1][2]}, 0, 255, 255, 255);
    check_px("bc places", (uint8_t[4]){(uint8_t)place[0], (uint8_t)place[1], (uint8_t)place[2], (uint8_t)place[3]}, 0, 3, 1, 2);
}

static void test_bc7_modes(void) {
    uint8_t out[16][4];

    // Reserved block (byte 0 == 0) -> all zeros.
    uint8_t zero[16] = {0};
    bc7_decode(zero, out);
    check_px("bc7 reserved", out[0], 0, 0, 0, 0);

    // Mode 6: 1 subset, 7-bit RGBA + 1 ep p-bit (8-bit exact), 4-bit indices.
    {
        uint8_t b[16] = {0};
        int pos = 0;
        put_bits(b, &pos, 1u << 6, 7);       // mode 6
        put_bits(b, &pos, 100 >> 1, 7);      // R0 = 100 (p=0)
        put_bits(b, &pos, 200 >> 1, 7);      // R1 = 201 (p=1)
        put_bits(b, &pos, 20 >> 1, 7);       // G0 = 20
        put_bits(b, &pos, 40 >> 1, 7);       // G1 = 41
        put_bits(b, &pos, 10 >> 1, 7);       // B0 = 10
        put_bits(b, &pos, 30 >> 1, 7);       // B1 = 31
        put_bits(b, &pos, 128 >> 1, 7);      // A0 = 128
        put_bits(b, &pos, 254 >> 1, 7);      // A1 = 255
        put_bits(b, &pos, 0, 1);             // p0 = 0
        put_bits(b, &pos, 1, 1);             // p1 = 1
        put_bits(b, &pos, 0, 3);             // texel 0 (anchor): idx 0 -> ep0
        put_bits(b, &pos, 15, 4);            // texel 1: idx 15 -> ep1
        bc7_decode(b, out);
        check_px("bc7 m6 t0", out[0], 100, 20, 10, 128);
        check_px("bc7 m6 t1", out[1], 201, 41, 31, 255);
    }

    // Mode 5: 1 subset, 2-bit rotation (1 = swap R and A), 7-bit RGB, 8-bit A, 2-bit color & alpha indices.
    {
        uint8_t b[16] = {0};
        int pos = 0;
        put_bits(b, &pos, 1u << 5, 6);       // mode 5
        put_bits(b, &pos, 1, 2);             // rot = 1 (swap R <-> A)
        put_bits(b, &pos, 0x00, 7);          // R0 = 0
        put_bits(b, &pos, 0x7f, 7);          // R1 = 255
        put_bits(b, &pos, 0x40, 7);          // G0 = 129
        put_bits(b, &pos, 0x40, 7);          // G1 = 129
        put_bits(b, &pos, 0x20, 7);          // B0 = 64
        put_bits(b, &pos, 0x20, 7);          // B1 = 64
        put_bits(b, &pos, 50, 8);            // A0 = 50
        put_bits(b, &pos, 200, 8);           // A1 = 200
        put_bits(b, &pos, 0, 1);             // color idx 0 (anchor) -> R=0
        put_bits(b, &pos, 3, 2);             // color idx 1 -> R=255
        for (int i = 2; i < 16; i++) put_bits(b, &pos, 0, 2);
        put_bits(b, &pos, 0, 1);             // alpha idx 0 (anchor) -> A=50
        put_bits(b, &pos, 3, 2);             // alpha idx 1 -> A=200
        bc7_decode(b, out);
        // After rot=1 (R <-> A): texel 0 has (50, 129, 64, 0), texel 1 has (200, 129, 64, 255).
        check_px("bc7 m5 rot t0", out[0], 50, 129, 64, 0);
        check_px("bc7 m5 rot t1", out[1], 200, 129, 64, 255);
    }

    // Mode 4: 1 subset, rot=0, isel=1 (color uses 3-bit ib2, alpha uses 2-bit ib), 5-bit RGB, 6-bit A.
    {
        uint8_t b[16] = {0};
        int pos = 0;
        put_bits(b, &pos, 1u << 4, 5);       // mode 4
        put_bits(b, &pos, 0, 2);             // rot = 0
        put_bits(b, &pos, 1, 1);             // isel = 1
        put_bits(b, &pos, 0, 5);             // R0 = 0
        put_bits(b, &pos, 31, 5);            // R1 = 255
        put_bits(b, &pos, 0, 5);             // G0 = 0
        put_bits(b, &pos, 0, 5);             // G1 = 0
        put_bits(b, &pos, 0, 5);             // B0 = 0
        put_bits(b, &pos, 0, 5);             // B1 = 0
        put_bits(b, &pos, 0, 6);             // A0 = 0
        put_bits(b, &pos, 63, 6);            // A1 = 255
        put_bits(b, &pos, 0, 1);             // idx1[0] (2-bit, used for alpha): 0 -> A=0
        put_bits(b, &pos, 3, 2);             // idx1[1] -> A=255
        for (int i = 2; i < 16; i++) put_bits(b, &pos, 0, 2);
        put_bits(b, &pos, 0, 2);             // idx2[0] (3-bit, used for color): 0 -> R=0
        put_bits(b, &pos, 7, 3);             // idx2[1] -> R=255
        bc7_decode(b, out);
        check_px("bc7 m4 isel t0", out[0], 0, 0, 0, 0);
        check_px("bc7 m4 isel t1", out[1], 255, 0, 0, 255);
    }

    // Mode 7: 2 subsets (partition 0: left half sub 0, right half sub 1; anchor2[0] = 15), 5-bit RGBA + ep p-bit, 2-bit idx.
    {
        uint8_t b[16] = {0};
        int pos = 0;
        put_bits(b, &pos, 1u << 7, 8);       // mode 7
        put_bits(b, &pos, 0, 6);             // partition 0
        // R0,R1 (sub0), R2,R3 (sub1)
        put_bits(b, &pos, 0, 5); put_bits(b, &pos, 0, 5); put_bits(b, &pos, 31, 5); put_bits(b, &pos, 31, 5);
        // G0..G3
        put_bits(b, &pos, 31, 5); put_bits(b, &pos, 31, 5); put_bits(b, &pos, 0, 5); put_bits(b, &pos, 0, 5);
        // B0..B3
        put_bits(b, &pos, 0, 5); put_bits(b, &pos, 0, 5); put_bits(b, &pos, 0, 5); put_bits(b, &pos, 0, 5);
        // A0..A3
        put_bits(b, &pos, 31, 5); put_bits(b, &pos, 31, 5); put_bits(b, &pos, 0, 5); put_bits(b, &pos, 31, 5);
        // p-bits: sub0 (1,1), sub1 (0,1)
        put_bits(b, &pos, 1, 1); put_bits(b, &pos, 1, 1); put_bits(b, &pos, 0, 1); put_bits(b, &pos, 1, 1);
        // indices: texel 0 (anchor, 1 bit)=0, texel 2 (sub1, 2 bits)=3 -> ep3 (R=255, A=255), texel 15 (anchor2=15, 1 bit)=0 -> ep2 (R=251, A=0)
        for (int i = 0; i < 16; i++) {
            const int bits = (i == 0 || i == 15) ? 1 : 2;
            put_bits(b, &pos, i == 2 ? 3u : 0u, bits);
        }
        bc7_decode(b, out);
        check_px("bc7 m7 sub0 t0", out[0], 4, 255, 4, 255);
        check_px("bc7 m7 sub1 t2", out[2], 255, 4, 4, 255);
        check_px("bc7 m7 sub1 t15", out[15], 251, 0, 0, 0);
    }

    // Mode 1: 2 subsets (partition 0), 6-bit RGB + shared p-bit, alpha=255, 3-bit indices.
    {
        uint8_t b[16] = {0};
        int pos = 0;
        put_bits(b, &pos, 1u << 1, 2);       // mode 1
        put_bits(b, &pos, 0, 6);             // partition 0
        // R0,R1 (sub0=0), R2,R3 (sub1=63)
        put_bits(b, &pos, 0, 6); put_bits(b, &pos, 0, 6); put_bits(b, &pos, 63, 6); put_bits(b, &pos, 63, 6);
        // G0..G3
        put_bits(b, &pos, 0, 6); put_bits(b, &pos, 0, 6); put_bits(b, &pos, 0, 6); put_bits(b, &pos, 0, 6);
        // B0..B3
        put_bits(b, &pos, 63, 6); put_bits(b, &pos, 63, 6); put_bits(b, &pos, 0, 6); put_bits(b, &pos, 0, 6);
        // shared p-bits: sub0=1, sub1=1
        put_bits(b, &pos, 1, 1); put_bits(b, &pos, 1, 1);
        bc7_decode(b, out);
        check_px("bc7 m1 sub0", out[0], 2, 2, 255, 255);
        check_px("bc7 m1 sub1", out[2], 255, 2, 2, 255);
    }
}

int main(void) {
    test_bc1();
    test_bc2();
    test_bc4_and_bc3();
    test_bc7_modes();
    if (failures) return 1;
    puts("bc_decode_test: all checks passed");
    return 0;
}
