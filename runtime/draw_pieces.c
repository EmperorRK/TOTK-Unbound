// Cutting a draw where its pieces lie on each other (draw_pieces.h).
#include "draw_pieces.h"

#include <stdlib.h>
#include <string.h>

enum { SPAN = 1 << 24, KEEP = 1 << 20, GROUP = 16 };    // indices at most from lowest to highest; bytes; runs

typedef float Float4 __attribute__((vector_size(16)));  // x, y, z and 0
typedef int32_t Int4 __attribute__((vector_size(16)));
typedef struct { Float4 low, high; } Box;

// ---- memory: one block for everything about a draw, laid out anew for each. The boxes and positions go first, as they need 16
static uint64_t of16(uint64_t n) { return (n + 15) & ~15ull; }

static uint8_t *room_for(Pieces *p, uint64_t bytes) {
    if (bytes > p->room) {
        pieces_free(p);
        if (!(p->memory = malloc(bytes + 16))) return NULL;
        p->room = bytes;
    }
    return (uint8_t *)(uintptr_t)of16((uintptr_t)p->memory);
}

void pieces_free(Pieces *p) {
    free(p->memory);
    *p = (Pieces){0};
}

void pieces_done(Pieces *p) {
    if (p->room > KEEP) pieces_free(p);
}

static uint64_t positions_size(uint32_t corners) { return corners * sizeof(Float4); }   // no more vertices than corners
static uint64_t boxes_size(uint32_t triangles) { return triangles * sizeof(Box); }

// ---- pieces
static uint32_t first_of(uint32_t *parent, uint32_t v) {    // the piece's vertex with the lowest number
    while (parent[v] != v) v = parent[v] = parent[parent[v]];
    return v;
}

static uint32_t tie(uint32_t *parent, uint32_t a, uint32_t b) {
    a = first_of(parent, a), b = first_of(parent, b);
    uint32_t low = a < b ? a : b;
    return parent[a] = parent[b] = low;
}

int pieces_find(Pieces *p, const void *indices, uint32_t index_bytes, uint32_t triangles) {
    uint32_t n = 3 * triangles, low = UINT32_MAX, high = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t v = index_bytes == 1 ? ((const uint8_t *)indices)[i] : index_bytes == 2 ? ((const uint16_t *)indices)[i] : ((const uint32_t *)indices)[i];
        low = v < low ? v : low, high = v > high ? v : high;
    }
    if (!n || high - low >= SPAN) return 0;

    // The used indices become 0, 1, 2 ... without a hash: a bit for each, and the number of bits before each word of them
    uint32_t words = (high - low) / 64 + 1;
    uint64_t sizes[] = {positions_size(n), boxes_size(triangles), 8ull * words, 4ull * words, sizeof(PieceRun) * (uint64_t)triangles, 4ull * n, 4ull * n, 4ull * n};
    uint64_t all = 0, at[8];
    for (int k = 0; k < 8; k++) at[k] = all, all += of16(sizes[k]);
    uint8_t *m = room_for(p, all);
    if (!m) return 0;
    uint64_t *used = (uint64_t *)(m + at[2]);
    uint32_t *before = (uint32_t *)(m + at[3]), *parent = (uint32_t *)(m + at[7]), *corner = (uint32_t *)(m + at[5]), *vertex = (uint32_t *)(m + at[6]);
    p->run = (PieceRun *)(m + at[4]), p->corner = corner, p->vertex = vertex;
    p->lowest = low, p->highest = high, p->triangles = triangles;

    memset(used, 0, sizes[2]);
    for (uint32_t i = 0; i < n; i++) {
        corner[i] = (index_bytes == 1 ? ((const uint8_t *)indices)[i] : index_bytes == 2 ? ((const uint16_t *)indices)[i] : ((const uint32_t *)indices)[i]) - low;
        if (corner[i] > high - low) return 0;   // the game writes them while we read
        used[corner[i] / 64] |= 1ull << corner[i] % 64;
    }
    uint32_t count = 0;
    for (uint32_t w = 0; w < words; w++) {
        before[w] = count;
        for (uint64_t left = used[w]; left; left &= left - 1) vertex[count] = w * 64 + (uint32_t)__builtin_ctzll(left), parent[count] = count, count++;
    }
    p->vertices = count;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t w = corner[i] / 64;
        corner[i] = before[w] + (uint32_t)__builtin_popcountll(used[w] & ((1ull << corner[i] % 64) - 1));
    }

    for (uint32_t i = 0; i < n; i += 3) tie(parent, tie(parent, corner[i], corner[i + 1]), corner[i + 2]);
    p->runs = 0;
    for (uint32_t t = 0; t < triangles; t++) {
        uint32_t piece = first_of(parent, corner[3 * t]);
        if (!p->runs || p->run[p->runs - 1].piece != piece) p->run[p->runs++].piece = piece;
        p->run[p->runs - 1].end = t + 1;
    }
    return 1;
}

// ---- boxes
static int any(Int4 v) { return (v[0] | v[1] | v[2]) != 0; }
static Float4 lower(Float4 a, Float4 b) { Int4 m = a < b; return (Float4)((m & (Int4)a) | (~m & (Int4)b)); }
static Float4 upper(Float4 a, Float4 b) { Int4 m = a > b; return (Float4)((m & (Int4)a) | (~m & (Int4)b)); }
static Box both(Box a, Box b) { return (Box){lower(a.low, b.low), upper(a.high, b.high)}; }

// Farther than `near` from each other along an axis
static int far_apart(const Box *a, const Box *b, Float4 near) { return any((a->low > b->high + near) | (b->low > a->high + near)); }

// May a pixel show both? Along an axis where one of them is flat, they have to come within `near`: a decal lies a little above
// what it covers. Along any other, they have to overlap by more than an edge: a pixel on a common edge belongs to one of them.
static int touch(const Box *a, const Box *b, Float4 near) {
    Int4 flat = (a->high - a->low <= near) | (b->high - b->low <= near);
    Int4 off = (a->low > b->high + near) | (b->low > a->high + near), beside = (a->low >= b->high) | (b->low >= a->high);
    return !any((flat & off) | (~flat & beside));
}

// A half float without its sign is a float with other offsets: shifted into place, it is 2^112 times too small
static float half(uint16_t h) {
    uint32_t bits = (uint32_t)(h & 0x7fff) << 13;
    float f;
    memcpy(&f, &bits, 4);
    f = (h & 0x7c00) == 0x7c00 ? 1e38f : f * 0x1p112f;  // infinite or not a number: as good as too large
    return h >> 15 ? -f : f;
}

static int read_position(const uint8_t *from, int number, Float4 *out) {
    Float4 v = {0};
    uint16_t u[3];
    if (number == PIECE_FLOAT) memcpy(&v, from, 12);
    else {
        memcpy(u, from, 6);
        for (int c = 0; c < 3; c++) v[c] = number == PIECE_HALF ? half(u[c]) : number == PIECE_SIGNED ? (float)(int16_t)u[c] : (float)u[c];
    }
    *out = v;
    const Float4 most = {1e30f, 1e30f, 1e30f, 1e30f};
    return !any(~((v <= most) & (v >= -most)));
}

int pieces_join(Pieces *p, const PiecePositions *at) {
    Float4 *position = (Float4 *)(uintptr_t)of16((uintptr_t)p->memory);
    Box *box = (Box *)((uint8_t *)position + of16(positions_size(3 * p->triangles)));
    for (uint32_t v = 0; v < p->vertices; v++)
        if (!read_position(at->lowest + (uint64_t)p->vertex[v] * at->stride, at->number, &position[v])) return 0;
    Box all = {position[p->corner[0]], position[p->corner[0]]};
    for (uint32_t r = 0, i = 0; r < p->runs; r++) {
        Float4 first = position[p->corner[i]];
        box[r] = (Box){first, first};
        for (; i < 3 * p->run[r].end; i++) box[r] = both(box[r], (Box){position[p->corner[i]], position[p->corner[i]]});
        all = both(all, box[r]);
    }
    // In proportion to the draw, so that it is the same for positions in floats and in whole numbers
    Float4 size = all.high - all.low;
    float near = (size[0] > size[1] ? size[0] : size[1]) > size[2] ? (size[0] > size[1] ? size[0] : size[1]) : size[2];
    Float4 close = {near / 4096, near / 4096, near / 4096, near / 4096};

    // A run is compared with the box around every GROUP runs first, and with each of them only when it comes near that
    Box group[PIECES_TOGETHER / GROUP];
    uint32_t parts = 0;
    for (uint32_t r = 0, start = 0; r < p->runs; r++) {
        int cut = r - start == PIECES_TOGETHER;
        for (uint32_t g = start; g < r && !cut; g += GROUP) {
            if (far_apart(&box[r], &group[(g - start) / GROUP], close)) continue;
            for (uint32_t q = g; q < r && q < g + GROUP && !cut; q++) cut = p->run[q].piece != p->run[r].piece && touch(&box[r], &box[q], close);
        }
        if (cut) start = r;
        Box *mine = &group[(r - start) / GROUP];
        *mine = (r - start) % GROUP ? both(*mine, box[r]) : box[r];
        if (cut || !r) parts++;
        p->vertex[parts - 1] = p->run[r].end;   // the ends wait here, as the runs' pieces are still asked for
    }
    for (uint32_t k = 0; k < parts; k++) p->run[k].end = p->vertex[k];
    p->runs = parts;
    return 1;
}
