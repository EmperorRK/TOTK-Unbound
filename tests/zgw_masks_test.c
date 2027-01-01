// Unit test for runtime/zgw_masks.c: masks taken out of a made up model, packed and unpacked, and models it must leave
// alone. With <in.bfres.mc> <patch id> <out> it does the same to a real model and writes the result.
#include "zgw_masks.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zstd.h>

static int failures;
static void check(int ok, const char *what) {
    if (!ok) fprintf(stderr, "FAIL: %s\n", what), failures++;
}
static void put(uint8_t *b, size_t at, uint64_t v, int n) { memcpy(b + at, &v, (size_t)n); }

enum { SIZE = 0x3000, POOL = 0x2000, SHAPES = 5 };
static const struct { const char *name; int format; uint32_t count; } shapes[SHAPES] = {
    {"Face__Mt_Face", 1, 60}, {"Mask__Mt_A", 1, 30}, {"MaskFeather__Mt_A", 2, 12}, {"MaskStrap__Mt_A", 1, 24}, {"Mask__Mt_A_1", 1, 6},
};
static const ZgwMask glide = {"t", "T", {"M"}, {"Cord", "Mask", "MaskFeather"}}, other = {"t", "T", {"M"}, {"Helm"}};
static size_t begin[SHAPES], bytes[SHAPES];

static void model(uint8_t *b) {
    memset(b, 0, SIZE);
    memcpy(b, "FRES", 4);
    put(b, 0xb0, 0x100, 8), put(b, 0x108, POOL, 8);
    size_t data = 0x40;
    for (int i = 0; i < SHAPES; i++) {
        size_t s = 0x200 + (size_t)i * 0x60, v = 0x600 + (size_t)i * 0x60, m = 0x800 + (size_t)i * 0x38, t = 0xa00 + (size_t)i * 0x40;
        memcpy(b + s, "FSHP", 4), memcpy(b + v, "FVTX", 4);
        put(b, s + 8, t, 8), put(b, s + 0x10, v, 8), put(b, s + 0x18, m, 8);
        put(b, t, strlen(shapes[i].name), 2), memcpy(b + t + 2, shapes[i].name, strlen(shapes[i].name));
        put(b, m + 0x20, data, 4), put(b, m + 0x28, (uint64_t)shapes[i].format, 4), put(b, m + 0x2c, shapes[i].count, 4);
        begin[i] = POOL + data, bytes[i] = shapes[i].count * (shapes[i].format == 1 ? 2u : 4u), data += bytes[i];
    }
    for (size_t k = POOL; k < SIZE; k++) b[k] = (uint8_t)(k % 251 + 1);
}

static size_t pack(uint8_t *out, size_t cap, const uint8_t *raw) {
    uint8_t *z = malloc(cap);
    ZSTD_CCtx *c = ZSTD_createCCtx();
    ZSTD_CCtx_setParameter(c, ZSTD_c_contentSizeFlag, 0);
    size_t n = ZSTD_compress2(c, z, cap, raw, SIZE);
    ZSTD_freeCCtx(c);
    memcpy(out, "MCPK\1\1\0\0", 8), put(out, 8, (SIZE >> 12) << 5 | 12, 4), memcpy(out + 12, z + 4, n - 4);
    free(z);
    return n + 8;
}

static void made_up(void) {
    static uint8_t raw[SIZE], want[SIZE], in[SIZE * 2], again[SIZE + 4096], z[SIZE * 2];
    model(raw), memcpy(want, raw, SIZE);
    for (int i = 0; i < SHAPES; i++)
        if (i == 1 || i == 2 || i == 4) memset(want + begin[i], 0, bytes[i]);
    size_t n = pack(in, sizeof in, raw), out_n = 0;
    void *out = NULL;
    check(zgw_mask_model(in, n, &glide, &out, &out_n) == 3, "both parts and the second half of one are taken out");
    if (out) {
        check(out_n > 12 && !memcmp(out, in, 12), "the head stays");
        memcpy(z, "\x28\xb5\x2f\xfd", 4), memcpy(z + 4, (uint8_t *)out + 12, out_n - 12);
        check(ZSTD_decompress(again, sizeof again, z, out_n - 8) == SIZE && !memcmp(again, want, SIZE),
              "only the mask's triangles change: not the face, nor a part whose name only begins alike");
        free(out);
    }
    out = NULL;
    check(!zgw_mask_model(in, n, &other, &out, &out_n) && !out, "a model without the part");
    check(!zgw_mask_model(in, n - 9, &glide, &out, &out_n) && !out, "a file cut short");
    in[n] = 7;
    check(!zgw_mask_model(in, n + 1, &glide, &out, &out_n) && !out, "data behind the frame");
    check(!zgw_mask_model("nothing at all", 14, &glide, &out, &out_n) && !out, "another file");
    // broken models: nothing changes, also not the parts that are fine
    static const struct { size_t at; uint64_t v; int n; const char *what; } bad[] = {
        {0x200 + 0x60 * 4 + 0x18, SIZE - 8, 8, "a mesh past the end"}, {0x800 + 0x38 * 4 + 0x2c, 0x7fffffff, 4, "more triangles than the file"},
        {0x800 + 0x38 * 4 + 0x20, 0xfffffff0, 4, "triangles past the end"}, {0x800 + 0x38 * 4 + 0x28, 9, 4, "an unknown index format"},
        {0xee, 8, 1, "geometry in another part"}, {0xb0, SIZE, 8, "no buffer info"},
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        model(raw), put(raw, bad[i].at, bad[i].v, bad[i].n), memcpy(want, raw, SIZE);
        check(!zgw_mask_strip(raw, SIZE, &glide) && !memcmp(raw, want, SIZE), bad[i].what);
    }
    model(raw), put(raw, 0xa00 + 0x40 * 4, 0xffff, 2);
    check(zgw_mask_strip(raw, SIZE, &glide) == 2, "a name past the end is no name");
}

static void table(void) {
    for (int i = 0; i < ZGW_MASKS; i++) {
        check(zgw_masks[i].id && !strncmp(zgw_masks[i].id, "zgw-no-mask-", 12) && zgw_masks[i].name && zgw_masks[i].models[0] && zgw_masks[i].parts[0],
              "every mask is filled in");
        for (int k = 0; k < i; k++) check(strcmp(zgw_masks[i].id, zgw_masks[k].id) != 0, "every id once");
    }
}

static int real(char **a) {
    const ZgwMask *mask = NULL;
    for (int i = 0; i < ZGW_MASKS; i++) if (!strcmp(zgw_masks[i].id, a[2])) mask = &zgw_masks[i];
    FILE *f = fopen(a[1], "rb");
    if (!f || !mask) return 2;
    static uint8_t in[32 << 20];
    size_t n = fread(in, 1, sizeof in, f), out_n = 0;
    fclose(f);
    void *out = NULL;
    int gone = zgw_mask_model(in, n, mask, &out, &out_n);
    printf("%s: %d shapes, %zu -> %zu bytes\n", a[2], gone, n, out_n);
    if (!gone || !(f = fopen(a[3], "wb"))) return 1;
    int ok = fwrite(out, 1, out_n, f) == out_n;
    fclose(f), free(out);
    return !ok;
}

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "--list")) {
        for (int i = 0; i < ZGW_MASKS; i++)
            for (int k = 0; k < 2 && zgw_masks[i].models[k]; k++)
                {
                printf("%s %s", zgw_masks[i].id, zgw_masks[i].models[k]);
                for (int p = 0; p < 3 && zgw_masks[i].parts[p]; p++) printf(" %s", zgw_masks[i].parts[p]);
                puts("");
            }
        return 0;
    }
    if (argc == 4) return real(argv);
    table(), made_up();
    if (!failures) puts("zgw_masks: ok");
    return failures != 0;
}
