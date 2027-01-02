// One draw whose own triangles lie on each other, and sample what they draw to (feedback.h, docs/maxwell.md 1.9).
//
// The decals on the G-buffer mix in the shader: read albedo and normal at the pixel, write them back, blending off. In one
// draw of Hyrule Castle's floors (fragment shaders eca3008f8dd6b919, 9227b162aca00d33, adcdc043c21ff486) dirt lies on tiles.
// The console gives the dirt what the tile wrote. In Vulkan only a barrier does, and there is none inside a draw: on an RTX
// 5070 the floor was dirty in some squares of 16x16 pixels and clean in others, and others again in the next frame.
//
// So the draw is recorded in parts with a barrier between them, cut where its pieces lie on each other (draw_pieces.h):
// - Without depth writes, and with a depth test that only the surface already there passes, two pieces share a pixel only
//   where they touch in space. Cuts go there. Of the 12,298 runs of the largest decal in the castle's dining hall 1,545 parts
//   remain.
// - Otherwise any two pieces may share a pixel, one in front of the other, and every run is a part. The foot of a lava fall
//   does that (FldObj_DeathMtLavaFall_B_06, d924b49c451e7047: three pieces, writing depth). So do caves and terrain
//   (7952156a8ff8a724), where nothing is seen of it and it would take 6,000 barriers a frame: a draw that writes depth is cut
//   only when it is small.
//
// Finding the parts takes longer than the draw, so they are kept until the game writes to the indices or positions.
#include "feedback.h"

#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "draw_pieces.h"
#include "gfx.h"
#include "host.h"
#include "nvn_hmap.h"

enum {
    TRIANGLES = 1 << 16, PARTS = 4096,                  // a larger draw, or one in more parts, stays whole
    DEPTH_TRIANGLES = 1 << 10, DEPTH_PARTS = 8,         // the same for one that writes depth
    UNWATCHED_TRIANGLES = 1 << 12,                      // in memory where writes go unseen: it is cut again at every draw
};

// ---- how many barriers a frame
//
// On AMD each waits until the whole GPU has run dry. By the mossy walls at Nachoyah Shrine and in the Lightning Temple there
// are 3,000 to 4,000 in a frame: 30 ms on an RX 6600 (#195), where an RTX 4090 takes 0.12 ms for 650. The dining hall has 282.
// So on AMD, what comes after the first 256 stays whole.
enum { AMD_BARRIERS = 256 };

static uint32_t most_barriers(void) {
    static int64_t most = -1;
    if (most >= 0) return (uint32_t)most;
    const char *set = cfg_get("TOTK_FEEDBACK_SPLIT");
    int off = set && !strcmp(set, "0"), always = set && !strcmp(set, "1"), few = vk_caps.amd && !always;
    most = off ? 0 : few ? AMD_BARRIERS : UINT32_MAX;
    rt_log("vk_exec: decal draws split for feedback: %s (feedback_split = %s)", off ? "off" : few ? "up to 256 barriers a frame (AMD)" : "every one",
           set && *set ? set : "auto");
    return (uint32_t)most;
}

// Takes n barriers out of this frame's. The parts of a submission are recorded on several threads, so the frame and what it
// has used are one number, changed in one step
static int take_barriers(uint32_t n) {
    static uint64_t taken;      // the frame above, the barriers below
    uint32_t most = most_barriers();
    if (most == UINT32_MAX) return 1;
    uint64_t frame = __atomic_load_n(&gfx_counters.frames, __ATOMIC_RELAXED) << 32, was = __atomic_load_n(&taken, __ATOMIC_RELAXED), is;
    do {
        uint32_t used = was >> 32 == frame >> 32 ? (uint32_t)was : 0;
        if (n > most - used) return 0;
        is = frame | (used + n);
    } while (!__atomic_compare_exchange_n(&taken, &was, is, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED));
    return 1;
}

// ---- what is kept
enum { KEPT = 512, PLACES = 4 };        // a draw has one of four neighbouring places
typedef struct {
    uint64_t indices, positions, positions_size, pools;     // positions: the buffer, 0 when every run is a part
    uint32_t count, index_bytes, attribute, stride;
    int32_t base_vertex;
    uint32_t zero;
} Key;
typedef struct { uint64_t at, size; uint32_t seen; } Watched;   // seen: the writes that the parts take in
typedef struct {
    Key key;
    Watched memory[2];                  // the indices; the positions, or size 0
    uint32_t epoch, parts;              // when that was last asked; 0: too many parts, or one
    uint32_t *end;                      // the triangle after each part
    uint64_t used;
} Cut;
struct FbSplits {
    Cut cut[KEPT];
    Pieces pieces;
    uint64_t clock;
};
_Static_assert(sizeof(Key) == 56, "the key has no gaps");

void feedback_forget_splits(FbSplits **kept) {
    FbSplits *k = *kept;
    if (!k) return;
    for (int i = 0; i < KEPT; i++) free(k->cut[i].end);
    pieces_free(&k->pieces);
    free(k);
    *kept = NULL;
}

// 1: watched, and not written since. Then a later look has to go back no further than this one
static int unchanged(Watched *w, uint32_t epoch) {
    uint32_t now = w->seen;
    if (w->size && vk_mem_changed_snap(w->at, w->size, w->seen, epoch, &now)) return 0;
    w->seen = now;
    return 1;
}

static int watch(Watched *w, uint64_t at, uint64_t size, uint32_t epoch) {     // 0: nobody watches that memory
    *w = (Watched){.at = at, .size = size};
    return vk_mem_changed_snap(at, size, 0, epoch, &w->seen) >= 0;
}

static Cut *place_for(FbSplits *k, const Key *key, int *found) {
    Cut *first = &k->cut[nvn_hm_hash(key, sizeof *key) % KEPT / PLACES * PLACES], *oldest = first;
    *found = 1;
    for (Cut *c = first; c < first + PLACES; c++) {
        if (!memcmp(&c->key, key, sizeof *key)) return c;
        if (c->used < oldest->used) oldest = c;
    }
    *found = 0;
    return oldest;
}

// ---- cutting
static int number_of(uint32_t format) {     // an NVNformat of three numbers, or of four
    switch (format) {
    case 0x22: case 0x2e: return PIECE_FLOAT;
    case 0x1d: case 0x29: return PIECE_HALF;
    case 0x1e: case 0x2a: case 0x20: case 0x2c: return PIECE_UNSIGNED;  // as fractions or whole: only the scale differs
    case 0x1f: case 0x2b: case 0x21: case 0x2d: return PIECE_SIGNED;
    default: return PIECE_NO_NUMBER;
    }
}

// Joins the runs that do not touch. 0: the positions cannot be read, and every run stays a part
static int join(Pieces *p, const Key *key, Watched *w, uint32_t epoch, int *watched) {
    va_st a;
    memcpy(&a, &key->attribute, sizeof a);
    int number = number_of(a.fmt);
    int64_t lowest = (int64_t)p->lowest + key->base_vertex;
    if (!key->positions || !number || lowest < 0) return 0;
    uint64_t from = (uint64_t)lowest * key->stride + a.offset;
    uint64_t size = (uint64_t)(p->highest - p->lowest) * key->stride + (number == PIECE_FLOAT ? 12 : 6);
    VkMemSpan sp;
    if (from + size > key->positions_size || !vk_mem_resolve(key->positions + from, size, &sp) || sp.alloc) return 0;
    Watched seen;
    int can_see = watch(&seen, key->positions + from, size, epoch);
    if (!can_see && p->triangles > UNWATCHED_TRIANGLES) return 0;
    *w = seen, *watched &= can_see;     // also when a position is no number: the next write may make it one
    return pieces_join(p, &(PiecePositions){(const uint8_t *)(uintptr_t)(key->positions + from), key->stride, number});
}

// The parts of the draw, into c. 0: it stays whole this time, and nothing can be kept about it
static int cut_up(Pieces *p, const Key *key, Cut *c, uint32_t epoch, int *keep) {
    uint32_t triangles = key->count / 3;
    *keep = watch(&c->memory[0], key->indices, (uint64_t)key->count * key->index_bytes, epoch);
    c->memory[1] = (Watched){0};
    if (!*keep && triangles > UNWATCHED_TRIANGLES) return 0;
    c->parts = 0;
    if (pieces_find(p, (const void *)(uintptr_t)key->indices, key->index_bytes, triangles)) {
        if (p->runs > 1 && key->positions) join(p, key, &c->memory[1], epoch, keep);
        uint32_t *end = p->runs > 1 && p->runs <= PARTS ? realloc(c->end, p->runs * sizeof *end) : NULL;
        for (uint32_t i = 0; end && i < p->runs; i++) end[i] = p->run[i].end;
        if (end) c->end = end, c->parts = p->runs;
    }
    pieces_done(p);
    c->key = *key, c->epoch = epoch;
    return 1;
}

int feedback_split(VkExec *ex, FbSplits **kept, const FbDraw *loop, const VkPipeState *st, const p_draw_idx *d, int host_readable) {
    static const uint8_t index_bytes[3] = {1, 2, 4};
    uint32_t triangles = d->count < 6 ? 0 : (uint32_t)d->count / 3;
    int writes_depth = st->ds.dt && st->ds.dw;
    if (!loop->self || d->prim != NVN_DRAW_PRIMITIVE_TRIANGLES || d->instances > 1 || !host_readable || !triangles ||
        triangles > (writes_depth ? DEPTH_TRIANGLES : TRIANGLES) || !most_barriers())
        return 0;
    if (!*kept && !(*kept = calloc(1, sizeof **kept))) return 0;
    FbSplits *k = *kept;

    Key key = {.indices = d->ibuf, .pools = vk_mem_pool_gen(), .count = (uint32_t)d->count, .index_bytes = index_bytes[d->itype], .base_vertex = d->base_vertex};
    int f = st->ds.df, only_the_surface = f == NVN_DEPTH_FUNC_LESS || f == NVN_DEPTH_FUNC_EQUAL || f == NVN_DEPTH_FUNC_LEQUAL;
    if (!writes_depth && st->ds.dt && only_the_surface && ex->depth.image && loop->position) {
        va_st a;
        memcpy(&a, &ex->pipe.vattr[0], sizeof a);
        if (a.stream < 16 && !ex->pipe.vstream[a.stream].divisor && ex->pipe.vstream[a.stream].stride) {
            key.attribute = ex->pipe.vattr[0], key.stride = ex->pipe.vstream[a.stream].stride;
            key.positions = ex->vbuf[a.stream].address, key.positions_size = ex->vbuf[a.stream].size;
        }
    }

    uint32_t epoch = vk_texture_epoch();
    int found, keep = 1;
    Cut *c = place_for(k, &key, &found);
    if (found && c->epoch != epoch) found = unchanged(&c->memory[0], epoch) && unchanged(&c->memory[1], epoch), c->epoch = epoch;
    if (!found && !cut_up(&k->pieces, &key, c, epoch, &keep)) keep = 0, c->parts = 0;
    c->used = ++k->clock;
    if (!keep) c->key = (Key){0}, c->used = 0;      // good for this draw only

    if (c->parts < 2 || (writes_depth && c->parts > DEPTH_PARTS) || !take_barriers(c->parts - 1)) return 0;
    for (uint32_t i = 0, start = 0; i < c->parts; start = c->end[i++]) {
        if (i) vkpr_order(ex, loop->self);
        vkCmdDrawIndexed(ex->cb, 3 * (c->end[i] - start), 1, 3 * start, d->base_vertex, (uint32_t)d->base_instance);
        ex->recorded++;
    }
    ex->fb_dirty |= loop->written;      // the last part's, with no barrier after them
    ex->fr.fb_splits++;
    return 1;
}
