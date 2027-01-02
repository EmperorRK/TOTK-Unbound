// Tests of runtime/feedback_split.c and draw_pieces.c: where draws are cut whose pieces lie on each other.
//
// The game's memory is a few made-up meshes of tiles and decals in all index and vertex formats. Each draw is compared with
// slow() below, which says in the plainest way what has to come out, also after the game wrote to a mesh, and however the
// cuts are kept in between.
//   split_test [random <seed>]      prints a number made from all that was recorded, to compare two versions
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "feedback.h"
#include "gfx.h"
#include "host.h"
#include "nvn_api.h"

static int failures;
#define CHECK(ok, ...) do { if (!(ok) && failures++ < 20) printf("%s:%d: ", __FILE__, __LINE__), printf(__VA_ARGS__), putchar('\n'); } while (0)

static uint64_t dice = 1;
static uint32_t rnd(uint32_t n) {
    dice ^= dice << 13, dice ^= dice >> 7, dice ^= dice << 17;
    return (uint32_t)((dice * 0x2545f4914f6cdd1dull >> 32) % n);
}

// ---- the program around it
typeof(gfx_counters) gfx_counters;
VkCaps vk_caps;
static const char *setting;
const char *cfg_get(const char *name) { CHECK(!strcmp(name, "TOTK_FEEDBACK_SPLIT"), "asks for %s", name); return setting; }
void rt_log(const char *fmt, ...) { (void)fmt; }

static uint32_t epoch = 1, writes = 1;
static uint64_t pools = 1;
uint32_t vk_texture_epoch(void) { return epoch; }
uint64_t vk_mem_pool_gen(void) { return pools; }

enum { MESHES = 24, TRIS = 700, CORNERS = 3 * TRIS, VERTS = 4 * TRIS, BYTES = VERTS * 40 + 64 };
typedef struct {
    uint8_t index[4 * CORNERS], vertex[BYTES];
    uint32_t index_written, vertex_written;
    int watched, in_video_memory;
    p_draw_idx d;
    va_st a;
    uint32_t stride, size;
    int depth_write, depth_test, func, divisor, position;
} Mesh;
static Mesh mesh[MESHES];

static Mesh *owner(uint64_t at, int *is_index) {
    for (int i = 0; i < MESHES; i++) {
        uint64_t x = (uint64_t)(uintptr_t)mesh[i].index, v = (uint64_t)(uintptr_t)mesh[i].vertex;
        if (at >= x && at < x + sizeof mesh[i].index) return *is_index = 1, &mesh[i];
        if (at >= v && at < v + sizeof mesh[i].vertex) return *is_index = 0, &mesh[i];
    }
    return NULL;
}
static uint64_t vertex_bytes;       // as last asked about
int vk_mem_changed_snap(uint64_t addr, uint64_t size, uint32_t since, uint32_t ep, uint32_t *now) {
    int is_index;
    *now = since;
    if (!size) return 0;
    Mesh *m = owner(addr, &is_index);
    CHECK(m && ep == epoch, "looks at no mesh");
    if (!is_index) vertex_bytes = size;
    *now = writes;
    return !m->watched ? -1 : (is_index ? m->index_written : m->vertex_written) > since;
}
int vk_mem_resolve(uint64_t addr, uint64_t size, VkMemSpan *out) {
    int is_index;
    Mesh *m = owner(addr, &is_index);
    *out = (VkMemSpan){0};
    CHECK(m && !is_index && addr + size <= (uint64_t)(uintptr_t)m->vertex + m->size, "looks outside the vertices");
    if (m->in_video_memory) out->alloc = (VmaAllocation)(uintptr_t)8;
    return 1;
}

static uint32_t part[2 * TRIS], parts, barriers;     // first index and count of each
static uint64_t sum = 1469598103934665603ull;
static void add(uint64_t v) { sum = (sum ^ v) * 1099511628211ull; }
static const p_draw_idx *now_drawn;
void rc_vkCmdDrawIndexed(VkCommandBuffer cb, uint32_t n, uint32_t inst, uint32_t first, int32_t base, uint32_t first_inst) {
    CHECK(cb == (VkCommandBuffer)(uintptr_t)4 && inst == 1 && base == now_drawn->base_vertex && first_inst == (uint32_t)now_drawn->base_instance, "draws something else");
    CHECK(barriers == parts, "%u barriers before part %u", barriers, parts);
    part[2 * parts] = first, part[2 * parts + 1] = n, parts++;
    add(first), add(n);
}
void vkpr_order(VkExec *ex, uint32_t attachments) { CHECK(attachments == 5, "a barrier for %#x", attachments); ex->fb_dirty &= ~attachments; barriers++; }

// ---- meshes
static void put_vertex(Mesh *m, uint32_t v, const float at[3]) {
    uint8_t *to = m->vertex + (size_t)v * m->stride + m->a.offset;
    uint16_t u[3];
    switch (m->a.fmt) {
    case 0x22: case 0x2e: memcpy(to, at, 12); return;
    case 0x1d: case 0x29:
        for (int c = 0; c < 3; c++) {       // the numbers here are whole and small: exact in a half
            int e = 0;
            float f = frexpf(fabsf(at[c]), &e);
            u[c] = (uint16_t)((at[c] < 0) << 15 | (at[c] != 0 ? (e + 14) << 10 | ((int)(f * 2048) & 1023) : 0));
        }
        break;
    case 0x1f: case 0x2b: case 0x21: case 0x2d: for (int c = 0; c < 3; c++) u[c] = (uint16_t)(int16_t)at[c]; break;
    default: for (int c = 0; c < 3; c++) u[c] = (uint16_t)(at[c] + 200);
    }
    memcpy(to, u, 6);
}
static uint32_t get_index(const Mesh *m, uint32_t i) {
    return m->d.itype == 0 ? m->index[i] : m->d.itype == 1 ? ((const uint16_t *)(const void *)m->index)[i] : ((const uint32_t *)(const void *)m->index)[i];
}
static void put_index(Mesh *m, uint32_t i, uint32_t v) {
    if (m->d.itype == 0) m->index[i] = (uint8_t)v;
    else if (m->d.itype == 1) ((uint16_t *)(void *)m->index)[i] = (uint16_t)v;
    else ((uint32_t *)(void *)m->index)[i] = v;
}

// Tiles on a small grid, flat or upright or leaning, some of two triangles that share vertices, some of two that do not
static void fill(Mesh *m, int spread) {
    uint32_t tris = m->d.count / 3, verts = m->d.itype == 0 ? 250 : VERTS - 20, v = 0;
    int base = -m->d.base_vertex;       // what an index needs to come out at 0
    for (uint32_t t = 0; t < tris;) {
        if (v + 6 > verts) v = 0;
        float at[3] = {(float)((int)rnd((uint32_t)spread) * 4 - 60), (float)rnd(3), (float)((int)rnd((uint32_t)spread) * 4 - 60)};
        int lean = (int)rnd(6), two = t + 1 < tris && rnd(4), shared = (int)rnd(5);
        static const float edge[6][2] = {{0, 0}, {4, 0}, {0, 4}, {4, 4}, {4, 0}, {0, 4}};
        for (int k = 0; k < 6; k++) {
            float p[3] = {at[0] + edge[k][0], at[1] + (lean == 1 ? edge[k][1] : lean == 2 ? edge[k][0] / 2 : 0), at[2] + (lean == 1 ? 0 : edge[k][1])};
            put_vertex(m, v + (uint32_t)k, p);
        }
        static const int tile[2][6] = {{0, 1, 2, 3, 2, 1}, {0, 1, 2, 3, 4, 5}};
        for (int k = 0; k < (two ? 6 : 3); k++) put_index(m, 3 * t + (uint32_t)k, v + (uint32_t)(tile[!shared][k] + base));
        t += two ? 2 : 1, v += 6;
        if (!rnd(9) && t < tris && v > 20) {     // back to a piece from before
            for (uint32_t k = 0; k < 3; k++) put_index(m, 3 * t + k, get_index(m, k));
            t++;
        }
    }
}

static void make(Mesh *m) {
    static const uint8_t formats[] = {0x22, 0x2e, 0x1d, 0x29, 0x1e, 0x2a, 0x20, 0x2c, 0x1f, 0x2b, 0x21, 0x2d, 0x25};
    m->d = (p_draw_idx){.prim = NVN_DRAW_PRIMITIVE_TRIANGLES, .itype = (int32_t)rnd(3), .instances = (int32_t)rnd(2), .base_instance = (int32_t)rnd(3),
                        .ibuf = (uint64_t)(uintptr_t)m->index};
    m->d.count = (int32_t)(rnd(4) ? 6 + rnd(300) : 3 * (rnd(TRIS) + 1) - (rnd(9) == 0));
    m->d.base_vertex = m->d.itype ? -(int32_t)rnd(1000) : -(int32_t)rnd(3);
    m->a = (va_st){.fmt = formats[rnd(13) ? rnd(12) : 12], .offset = 4 * rnd(3), .stream = rnd(16)};
    m->stride = 12 + 4 * rnd(5), m->size = BYTES;
    m->watched = rnd(6) != 0, m->in_video_memory = !rnd(15), m->divisor = !rnd(25), m->position = rnd(15) != 0;
    m->depth_test = rnd(12) != 0, m->depth_write = !rnd(6), m->func = (int)(rnd(8) ? NVN_DEPTH_FUNC_LEQUAL : rnd(8) + 1);
    if (!rnd(25)) m->size = 200;
    fill(m, 2 + (int)rnd(30));
    if (m->a.fmt == 0x22 && !rnd(5)) put_vertex(m, rnd(20), (float[3]){1, NAN, 1});
    if (m->a.fmt == 0x22 && !rnd(5)) put_vertex(m, rnd(20), (float[3]){1, 2e30f, 1});
    if (m->a.fmt == 0x1d && !rnd(5)) memcpy(m->vertex + rnd(20) * m->stride + m->a.offset, (uint16_t[3]){0, 0xfc00, 0}, 6);
    m->index_written = m->vertex_written = ++writes;
}

// ---- what has to come out
static int get_vertex(const Mesh *m, int64_t v, float out[3]) {
    const uint8_t *from = m->vertex + v * (int64_t)m->stride + m->a.offset;
    uint16_t u[3];
    memcpy(u, from, 6);
    for (int c = 0; c < 3; c++) {
        switch (m->a.fmt) {
        case 0x22: case 0x2e: memcpy(&out[c], from + 4 * c, 4); break;
        case 0x1d: case 0x29: {
            int e = u[c] >> 10 & 31, f = u[c] & 1023;
            out[c] = e == 31 ? INFINITY : e ? ldexpf((float)(1024 + f), e - 25) : ldexpf((float)f, -24);
            if (u[c] >> 15) out[c] = -out[c];
            break;
        }
        case 0x1f: case 0x2b: case 0x21: case 0x2d: out[c] = (float)(int16_t)u[c]; break;
        default: out[c] = (float)u[c];
        }
        if (!(fabsf(out[c]) <= 1e30f)) return 0;
    }
    return 1;
}
typedef struct { float low[3], high[3]; } Extent;
static int may_meet(const Extent *a, const Extent *b, float near) {
    for (int c = 0; c < 3; c++) {
        int flat = a->high[c] - a->low[c] <= near || b->high[c] - b->low[c] <= near;
        if (flat ? a->low[c] > b->high[c] + near || b->low[c] > a->high[c] + near : a->low[c] >= b->high[c] || b->low[c] >= a->high[c]) return 0;
    }
    return 1;
}
static uint32_t slow(const Mesh *m, uint32_t *end) {
    static uint32_t piece[TRIS], run_piece[TRIS], run_end[TRIS];
    static Extent box[TRIS];
    uint32_t tris = (uint32_t)m->d.count / 3, runs = 0;
    for (uint32_t t = 0; t < tris; t++) piece[t] = t;
    for (int again = 1; again;) {       // the lowest number spreads over shared vertices
        again = 0;
        static uint32_t least[65536];
        memset(least, 0xff, sizeof least);
        for (uint32_t i = 0; i < 3 * tris; i++) {
            uint32_t *l = &least[get_index(m, i) & 65535];
            if (piece[i / 3] < *l) *l = piece[i / 3];
        }
        for (uint32_t i = 0; i < 3 * tris; i++)
            if (least[get_index(m, i) & 65535] < piece[i / 3]) piece[i / 3] = least[get_index(m, i) & 65535], again = 1;
    }
    for (uint32_t t = 0; t < tris; t++) {
        if (!runs || run_piece[runs - 1] != piece[t]) run_piece[runs++] = piece[t];
        run_end[runs - 1] = t + 1;
    }
    memcpy(end, run_end, runs * sizeof *end);
    int surface = m->func == NVN_DEPTH_FUNC_LESS || m->func == NVN_DEPTH_FUNC_EQUAL || m->func == NVN_DEPTH_FUNC_LEQUAL;
    if (m->depth_write && m->depth_test) return runs > 8 ? 1 : runs;
    if (!m->depth_test || !surface || !m->position || m->divisor || m->in_video_memory || m->a.fmt == 0x25) return runs;
    Extent all = {{1e30f, 1e30f, 1e30f}, {-1e30f, -1e30f, -1e30f}};
    for (uint32_t r = 0, i = 0; r < runs; r++) {
        box[r] = (Extent){{1e30f, 1e30f, 1e30f}, {-1e30f, -1e30f, -1e30f}};
        for (; i < 3 * run_end[r]; i++) {
            float p[3];
            int64_t v = (int64_t)get_index(m, i) + m->d.base_vertex;
            if (v < 0 || (uint64_t)v * m->stride + m->a.offset + (m->a.fmt == 0x22 || m->a.fmt == 0x2e ? 12 : 6) > m->size || !get_vertex(m, v, p)) return runs;
            for (int c = 0; c < 3; c++) {
                box[r].low[c] = fminf(box[r].low[c], p[c]), box[r].high[c] = fmaxf(box[r].high[c], p[c]);
                all.low[c] = fminf(all.low[c], p[c]), all.high[c] = fmaxf(all.high[c], p[c]);
            }
        }
    }
    float near = fmaxf(all.high[0] - all.low[0], fmaxf(all.high[1] - all.low[1], all.high[2] - all.low[2])) / 4096;
    uint32_t n = 0, start = 0;
    for (uint32_t r = 1; r < runs; r++) {
        int cut = r - start == 256;
        for (uint32_t q = start; q < r && !cut; q++) cut = run_piece[q] != run_piece[r] && may_meet(&box[q], &box[r], near);
        if (cut) end[n++] = run_end[r - 1], start = r;
    }
    end[n++] = run_end[runs - 1];
    return n;
}

static VkExec ex;
static FbSplits *kept;
static int draw(const Mesh *m, const FbDraw *loop, int readable) {
    static VkPipeState st;
    memset(&st, 0, sizeof st);
    st.ds.dt = m->depth_test != 0, st.ds.dw = m->depth_write != 0, st.ds.df = (uint8_t)m->func & 15;
    memcpy(&ex.pipe.vattr[0], &m->a, 4);
    ex.pipe.vstream[m->a.stream].stride = m->stride, ex.pipe.vstream[m->a.stream].divisor = m->divisor;
    ex.vbuf[m->a.stream].address = (uint64_t)(uintptr_t)m->vertex, ex.vbuf[m->a.stream].size = m->size;
    now_drawn = &m->d, parts = barriers = 0, ex.fb_dirty = 0;
    uint32_t recorded = ex.recorded;
    int split = feedback_split(&ex, &kept, loop, &st, &m->d, readable);
    CHECK(split == (parts > 1) && parts != 1 && ex.recorded - recorded == parts, "said %d, drew %u parts", split, parts);
    CHECK(ex.fb_dirty == (split ? loop->written : 0), "what was written is %#x", ex.fb_dirty);
    add((uint64_t)split);
    return split;
}
static const FbDraw LOOP = {.self = 5, .written = 7, .position = 1};
static void compare(const Mesh *m) {
    static uint32_t want[TRIS];
    uint32_t n = m->d.count >= 6 ? slow(m, want) : 1;
    draw(m, &(FbDraw){.self = 5, .written = 7, .position = m->position}, 1);
    int ok = parts == (n > 1 ? n : 0);
    for (uint32_t i = 0; i < parts && ok; i++) ok = part[2 * i] == (i ? 3 * want[i - 1] : 0) && part[2 * i] + part[2 * i + 1] == 3 * want[i];
    CHECK(ok, "mesh %d: %d indices of type %d, format %#x, stride %u: %u parts, not %u", (int)(m - mesh), m->d.count, m->d.itype, m->a.fmt, m->stride, parts, n);
}

static void start(const char *split, int amd) {
    memset(&ex, 0, sizeof ex);
    ex.cb = (VkCommandBuffer)(uintptr_t)4, ex.depth.image = (VkImage)(uintptr_t)8;
    setting = split, vk_caps.amd = amd;
    for (int i = 0; i < MESHES; i++) make(&mesh[i]);
}

static void random_draws(void) {
    uint32_t cut = 0;
    for (int frame = 0; frame < 120; frame++) {
        gfx_counters.frames++, epoch++;
        for (int k = 0; k < 40; k++) {
            Mesh *m = &mesh[rnd(MESHES)];
            compare(m), cut += parts > 1;
            switch (rnd(12)) {      // the game's writes are seen with the next epoch
            case 0: make(m), epoch++; break;
            case 1: fill(m, 2 + (int)rnd(8)), m->index_written = m->vertex_written = ++writes, epoch++; break;
            case 2: put_vertex(m, rnd(30), (float[3]){2, 1, 2}), m->vertex_written = ++writes, epoch++; break;
            case 3: put_index(m, rnd((uint32_t)m->d.count), get_index(m, 0)), m->index_written = ++writes, epoch++; break;
            case 4: pools++; break;
            case 5: m->stride = 12 + 4 * rnd(5); break;
            }
        }
    }
    CHECK(cut > 500, "only %u draws were cut", cut);
}

// A row of tiles on one spot, each a part of its own
static void pile(Mesh *m, uint32_t tiles) {
    *m = (Mesh){.watched = 1, .stride = 12, .size = BYTES, .depth_test = 1, .func = NVN_DEPTH_FUNC_LEQUAL, .position = 1, .a = {.fmt = 0x22},
                .d = {.prim = NVN_DRAW_PRIMITIVE_TRIANGLES, .itype = 1, .count = (int32_t)(3 * tiles), .instances = 1, .ibuf = (uint64_t)(uintptr_t)m->index}};
    for (uint32_t i = 0; i < 3 * tiles; i++) put_index(m, i, i), put_vertex(m, i, (float[3]){i % 3 == 1 ? 4 : 0, 0, i % 3 == 2 ? 4 : 0});
    m->index_written = m->vertex_written = ++writes, epoch++;
}

static void cases(void) {
    Mesh *m = &mesh[0];
    pile(m, 5);
    CHECK(draw(m, &LOOP, 1) && parts == 5, "five tiles on a spot: %u parts", parts);
    CHECK(!draw(m, &(FbDraw){.self = 0, .written = 7, .position = 1}, 1), "a draw that reads nothing it writes");
    CHECK(!draw(m, &LOOP, 0), "indices the CPU cannot read");
    m->d.instances = 2;
    CHECK(!draw(m, &LOOP, 1), "two instances");
    m->d.instances = 1, m->d.prim = NVN_DRAW_PRIMITIVE_TRIANGLES + 1;
    CHECK(!draw(m, &LOOP, 1), "no list of triangles");
    pile(m, 8), m->depth_write = 1;
    CHECK(draw(m, &LOOP, 1) && parts == 8, "eight runs that write depth");
    pile(m, 9), m->depth_write = 1;
    CHECK(!draw(m, &LOOP, 1), "nine runs that write depth");
    m->depth_test = 0;
    CHECK(draw(m, &LOOP, 1) && parts == 9, "depth writes do nothing without the test");
    // Side by side with a common edge, and then a little over it
    for (int over = 0; over < 2; over++) {
        pile(m, 2);
        for (uint32_t i = 3; i < 6; i++) put_vertex(m, i, (float[3]){(i == 4 ? 8 : 4) - over * 0.5f, 0, i == 5 ? 4 : 0});
        for (uint32_t i = 0; i < 6; i++) ((float *)(void *)m->vertex)[3 * i + 1] = i % 3 == 2 ? 1 : 0;      // not flat
        CHECK(draw(m, &LOOP, 1) == over, "tiles side by side, %d over the edge", over);
    }
    // Far from each other, more than are ever left together
    pile(m, 600);
    for (uint32_t i = 0; i < 1800; i++) put_vertex(m, i, (float[3]){(float)(i / 3 * 8 + (i % 3 == 1 ? 4 : 0)), 0, i % 3 == 2 ? 4 : 0});
    CHECK(draw(m, &LOOP, 1) && parts == 3 && part[2] == 768, "600 tiles apart: %u parts", parts);
    // What was seen last counts only as long as writes are seen, or the memory is the same
    pile(m, 3);
    CHECK(draw(m, &LOOP, 1) && vertex_bytes == 9 * 12, "looks for writes to %u bytes", (unsigned)vertex_bytes);
    for (int seen = 0; seen < 2; seen++) {
        pile(m, 3), m->watched = seen;
        CHECK(draw(m, &LOOP, 1) && parts == 3, "three tiles on a spot");
        for (uint32_t i = 6; i < 9; i++) put_vertex(m, i, (float[3]){i == 7 ? 54 : 50, 0, i == 8 ? 4 : 0});
        pools += (uint32_t)seen;
        CHECK(draw(m, &LOOP, 1) && parts == 2, "one moved away, %s: %u parts", seen ? "in new memory" : "unseen", parts);
    }
    // Vertices below the first, and past the last
    pile(m, 3), m->d.base_vertex = -1;
    CHECK(draw(m, &LOOP, 1) && parts == 3, "a vertex below the first");
    pile(m, 3), m->size = 9 * 12 - 1;
    CHECK(draw(m, &LOOP, 1) && parts == 3, "a vertex past the last");
    // No number, and then one
    for (int k = 0; k < 3; k++) {
        pile(m, 2);
        for (uint32_t i = 3; i < 6; i++) put_vertex(m, i, (float[3]){50, 0, (float)i});
        put_vertex(m, 0, (float[3]){0, k == 0 ? NAN : k == 1 ? 2e30f : -2e30f, 0});
        CHECK(draw(m, &LOOP, 1) && parts == 2, "a position that is no number");
        put_vertex(m, 0, (float[3]){0, 0, 0}), m->vertex_written = ++writes, epoch++;
        CHECK(!draw(m, &LOOP, 1), "the position is a number again");
    }
    // Indices too far from each other
    pile(m, 4), m->d.itype = 2;
    for (uint32_t i = 0; i < 12; i++) put_index(m, i, i * 0x10000000);
    CHECK(!draw(m, &LOOP, 1), "indices over the whole range");
    feedback_forget_splits(&kept);
    CHECK(!kept, "forgets");
    feedback_forget_splits(&kept);
}

static void budget(int limited) {
    pile(&mesh[0], 101);
    for (int frame = 0; frame < 3; frame++) {
        gfx_counters.frames++;
        int n = 0;
        for (int i = 0; i < 5; i++) n += draw(&mesh[0], &LOOP, 1);
        pile(&mesh[1], 57);
        pile(&mesh[2], 58);
        CHECK(draw(&mesh[2], &LOOP, 1) == !limited, "one barrier too many");
        int last = draw(&mesh[1], &LOOP, 1), more = draw(&mesh[1], &LOOP, 1);
        CHECK(limited ? n == 2 && last && !more : n == 5 && last && more, "frame %d: %d of 5 draws, then %d and %d", frame, n, last, more);
    }
}

int main(int argc, char **argv) {
    const char *what = argc > 1 ? argv[1] : "cases";
    if (argc > 2) dice = strtoull(argv[2], NULL, 0) * 0x9e3779b97f4a7c15ull | 1;
    int amd = !strcmp(what, "amd");
    start(!strcmp(what, "off") ? "0" : !strcmp(what, "always") ? "1" : NULL, amd || !strcmp(what, "always"));
    if (!strcmp(what, "off")) {
        pile(&mesh[0], 5);
        CHECK(!draw(&mesh[0], &LOOP, 1), "feedback_split = 0");
    } else if (amd || !strcmp(what, "always")) budget(amd);
    else if (!strcmp(what, "random")) random_draws(), printf("%016llx\n", (unsigned long long)sum);
    else cases();
    feedback_forget_splits(&kept);
    printf("split_test %s: %d failures\n", what, failures);
    return failures != 0;
}
