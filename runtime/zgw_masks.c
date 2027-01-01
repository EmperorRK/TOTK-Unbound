// ZGW's headgear without its masks. In these models the mask is a mesh of its own over a whole face and whole hair, so it
// can be left out. The start (rom_made.c) changes the model the game would read, whichever file that is, so this works
// together with the setup's patch for play without cel shading, which has its own copies of the same models.
//
// Not here: headgear with no hair or no head under the mask (the Bokoblin, Moblin, Lizalfos, Lynel and Horriblin masks,
// the Mask of Awakening, the Zonaite Helm and the helms of Vah Ruta, Vah Medoh and Vah Rudania).
//
// Every index of the mask's triangles is set to 0. Triangles without an area draw nothing, cast no shadow and are missed
// by rays, and no offset, count or size in the file changes.
#include "zgw_masks.h"

#include <stdlib.h>
#include <string.h>
#include <zstd.h>

const ZgwMask zgw_masks[ZGW_MASKS] = {
    {"zgw-no-mask-rubber", "Rubber Mask", {"Armor_046B.Armor_046B_Head"}, {"FaceMask"}},
    {"zgw-no-mask-sheikah-noble", "Sheikah Noble Kanzashi", {"Armor_012.Armor_012_Head_A", "Armor_012.Armor_012_Head_B"}, {"Mask"}},
    {"zgw-no-mask-sheikah", "Sheikah Mask", {"Armor_220.Armor_220_Head_A", "Armor_220.Armor_220_Head_B"}, {"Mask"}},
    {"zgw-no-mask-kunoichi", "Kunoichi Mask", {"Armor_Kunoichi.Armor_Kunoichi_Head"}, {"FaceMask"}},
    {"zgw-no-mask-yiga", "Yiga Mask", {"Armor_1300.Armor_1300_Head"}, {"HeadMask"}},
    {"zgw-no-mask-glide", "Glide Mask", {"Armor_1006.Armor_1006_Head"}, {"Mask", "MaskFeather"}},
    {"zgw-no-mask-miner", "Miner's Mask", {"Armor_1051.Armor_1051_Head"}, {"HeadGearMask"}},
    {"zgw-no-mask-depths", "Mask of the Depths", {"Armor_1141.Armor_1141_Head"}, {"Mask"}},
    {"zgw-no-mask-mystic", "Mystic Headpiece", {"Armor_1086.Armor_1086_Head"}, {"BunnyMask"}},
    {"zgw-no-mask-scholar", "Ancient Scholar's Aspect", {"Armor_1036.Armor_1036_Head"}, {"Mask", "MaskAccs"}},
    {"zgw-no-mask-majora", "Majora's Mask", {"Armor_172.Armor_172_Head"}, {"Mask"}},
    {"zgw-no-mask-korok", "Korok Mask", {"Armor_176.Armor_176_Head"}, {"Mask", "MaskFace"}},
    {"zgw-no-mask-evil-spirit", "Evil Spirit Mask", {"Armor_180.Armor_180_Head"}, {"Mask", "Stiches"}},
    {"zgw-no-mask-naboris", "Vah Naboris Divine Helm", {"Armor_184.Armor_184_Head"}, {"Helm", "ChinStraps", "Mask"}},
    {"zgw-no-mask-hornet", "Hornet Mask", {"Armor_Hornet.Armor_Hornet_Head"}, {"HornetMask"}},
};

// ---- the model: a bfres, little endian, its pointers offsets into the file. Buffer data starts at the pool, whose offset
// is in the buffer info (+0xb0, then +8). A shape is "FSHP": name +8, meshes +0x18; a name is a u16 length and the text. A
// mesh: index data +0x20 (from the pool), index format +0x28 (1 u16, 2 u32), index count +0x2c, first vertex +0x30.
static uint32_t rd32(const uint8_t *p) { uint32_t v; return memcpy(&v, p, 4), v; }

static int follow(const uint8_t *raw, size_t n, uint64_t at, size_t size, uint64_t *to) {   // the pointer at `at`, to size bytes
    if (at > n || n - at < 8) return 0;
    memcpy(to, raw + at, 8);
    return *to && *to <= n && n - *to >= size;
}

static int masked(const uint8_t *raw, size_t n, uint64_t name, const ZgwMask *mask) {
    size_t len = (size_t)(raw[name] | raw[name + 1] << 8);
    if (len > n - name - 2) return 0;
    for (int i = 0; i < 3 && mask->parts[i]; i++) {
        size_t k = strlen(mask->parts[i]);
        if (len >= k + 2 && !memcmp(raw + name + 2, mask->parts[i], k) && !memcmp(raw + name + 2 + k, "__", 2)) return 1;
    }
    return 0;
}

int zgw_mask_strip(uint8_t *raw, size_t n, const ZgwMask *mask) {
    uint64_t info, pool, at[16];
    size_t size[16];
    int found = 0;
    // Bit 3 of +0xee: the geometry is not in this part of the file
    if (n < 0x100 || memcmp(raw, "FRES", 4) || raw[0xee] & 8 || !follow(raw, n, 0xb0, 16, &info) ||
        !follow(raw, n, info + 8, 1, &pool)) return 0;
    for (size_t o = 0; o + 0x60 <= n; o += 8) {
        uint64_t name, vertices, mesh;
        if (memcmp(raw + o, "FSHP", 4) || !follow(raw, n, o + 8, 2, &name) || !follow(raw, n, o + 0x10, 4, &vertices) ||
            memcmp(raw + vertices, "FVTX", 4) || !masked(raw, n, name, mask)) continue;
        if (!follow(raw, n, o + 0x18, 0x38, &mesh) || found == 16) return 0;
        uint32_t format = rd32(raw + mesh + 0x28);
        uint64_t bytes = (uint64_t)rd32(raw + mesh + 0x2c) * (format == 1 ? 2 : 4), start = pool + rd32(raw + mesh + 0x20);
        if ((format != 1 && format != 2) || !bytes || start > n || bytes > n - start) return 0;
        at[found] = start, size[found++] = (size_t)bytes;
    }
    for (int i = 0; i < found; i++) memset(raw + at[i], 0, size[i]);
    return found;
}

// ---- the packing: "MCPK", 4 version bytes, a u32 with the unpacked size (rounded up, bits 5 on, << the low four bits), then one
// zstd frame without its four magic bytes and without its size
#define HEAD 12
#define MAGIC "\x28\xb5\x2f\xfd"

int zgw_mask_model(const void *in, size_t n, const ZgwMask *mask, void **out, size_t *out_n) {
    const uint8_t *p = in;
    if (n <= HEAD || memcmp(p, "MCPK", 4)) return 0;
    uint32_t w = rd32(p + 8);
    uint64_t room = (uint64_t)(w >> 5) << (w & 15);
    if (!room || room > 64u << 20) return 0;
    size_t zn = n - HEAD + 4, bound = ZSTD_compressBound((size_t)room);
    uint8_t *z = malloc(zn), *raw = malloc((size_t)room), *packed = malloc(HEAD - 4 + bound);
    ZSTD_CCtx *c = ZSTD_createCCtx();
    int gone = 0;
    if (z && raw && packed && c) {
        memcpy(z, MAGIC, 4), memcpy(z + 4, p + HEAD, n - HEAD);
        // Data behind the frame would be lost, so a file with some is left alone
        size_t got = ZSTD_findFrameCompressedSize(z, zn) == zn ? ZSTD_decompress(raw, (size_t)room, z, zn) : 0;
        if (got && !ZSTD_isError(got)) gone = zgw_mask_strip(raw, got, mask);
        if (gone) {
            ZSTD_CCtx_setParameter(c, ZSTD_c_compressionLevel, 9);
            ZSTD_CCtx_setParameter(c, ZSTD_c_contentSizeFlag, 0);
            size_t k = ZSTD_compress2(c, packed + HEAD - 4, bound, raw, got);
            if (ZSTD_isError(k) || memcmp(packed + HEAD - 4, MAGIC, 4)) gone = 0;
            else memcpy(packed, p, HEAD), *out = packed, *out_n = HEAD - 4 + k, packed = NULL;
        }
    }
    ZSTD_freeCCtx(c);
    free(z), free(raw), free(packed);
    return gone;
}
