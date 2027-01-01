// The ground under the other players' surroundings.
//
// While another player is far away, this game keeps the actors around them alive (coop_figures.c), but the game loads its map
// collision only around its own Link: 4 x 4 cells of 250 m, and the sky islands and the castle by their distance to him.
// Things around the others would have nothing to stand on here and sink. So the pieces around every other player are asked for
// by name, as the game itself does for caves and chasms.
//
// The map collision manager is module 9 of the scene of the map loader. Its fields: +0x18 the grid (first X and Z, cell size X
// and Z, cells in X and Z; ints), +0x930 the place it loads around, +0x940 the scene's name, +0xb61 bit 0 the Depths, +0xbd0
// how many of its 64 named entries are free (it drops a request silently when there is none). Its functions take the name as a
// pointer to a char *: ask main+0x671140(manager, &name, -1, -1, depths), drop main+0x1fcedd4(manager, &name), loaded?
// main+0x1fcf454(manager, &name). A cell is called <field>_<A..J>-<1..8>_X<0..3>_Z<0..3>; an island Sky/<name>, or
// Castle/<name> with flag 8. The loader's list of islands is at +0x3d90, its length at +0x3d88.
//
// The manager is only used on the thread that loads the map, inside the loader's own update.
// TOTK_PEER_GROUND=0 turns the asking off; which ground each player is on is still known.
#include "coop_ground.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "cfg.h"
#include "coop_actors.h"
#include "coop_at.h"
#include "coop_player.h"
#include "host.h"

enum {
    PIECES = 48,          // names held for the others, of the manager's 64
    SPARE = 8,            // entries left to the game's own caves and islands
    ASKS = 6,             // in one pass (the manager's queue holds 32)
    PASS_MS = 100, LINGER_MS = 3000, RETRY_MS = 8000, KNOWN_MS = 10000,
    OTHERS = COOP_MAX_PLAYERS, ISLANDS = 128, OWN_SPAN = 4,
};
#define ISLAND_NEAR 250.0f   // metres from an island's box; its actors load at about that distance

typedef struct { int32_t first[2], size[2], count[2]; } Grid;   // X, Z
typedef struct {
    uint64_t unknown0, name, unknown1[4];
    float max_x, max_z, min_x, unknown2, min_z, min_y, max_y, unknown3[3];
    uint8_t unknown4, flags, unknown5[6];
} Island;
_Static_assert(sizeof(Island) == 0x60 && offsetof(Island, max_x) == 0x30 && offsetof(Island, min_z) == 0x40 && offsetof(Island, flags) == 0x59, "the game's island");
typedef struct {
    char name[64];
    enum { FREE, WANTED, ASKED, LOADED } state;
    int depths, is_island;
    enum { UNWANTED, NEEDED, GAMES_OWN } need;
    int cell[2];   // X and Z in the grid; an island has none
    uint64_t needed_at, asked_at;
    Island island;
} Piece;

static struct { int ground; uint64_t at; } heard[COOP_PLAYERS];
static struct { int id; float pos[3]; } area[OTHERS];   // id -1: none
static PlatMutex lock = PLAT_MUTEX_INIT;                // the two above
static int own = COOP_GROUND_UNKNOWN;                   // atomic
static uint32_t asked_n, loaded_n;                      // atomic
static Piece piece[PIECES];                             // the loader's thread
static int held;

int coop_ground_own(void) { return __atomic_load_n(&own, __ATOMIC_RELAXED); }

static int ground_of(int id, uint64_t now) { return heard[id].at && now - heard[id].at < KNOWN_MS ? heard[id].ground : COOP_GROUND_NONE; }

int coop_ground_of(int id) {
    if (id < 0 || id >= COOP_PLAYERS) return COOP_GROUND_NONE;
    plat_mutex_lock(&lock);
    int g = ground_of(id, plat_now_ms());
    plat_mutex_unlock(&lock);
    return g;
}

int coop_ground_heard(int id, int ground) {
    if (id < 0 || id >= COOP_PLAYERS || ground < COOP_GROUND_NONE || ground > COOP_GROUND_DEPTHS) return 0;
    plat_mutex_lock(&lock);
    int is_new = !heard[id].at || heard[id].ground != ground;
    heard[id].ground = ground, heard[id].at = plat_now_ms();
    plat_mutex_unlock(&lock);
    return is_new;
}

void coop_ground_area(int slot, int id, const float pos[3]) {
    if (slot < 0 || slot >= OTHERS || id < 0 || id >= COOP_PLAYERS) return;
    plat_mutex_lock(&lock);
    area[slot].id = pos ? id + 1 : 0;   // + 1: a cleared table means none
    if (pos) memcpy(area[slot].pos, pos, sizeof area[slot].pos);
    plat_mutex_unlock(&lock);
}

void coop_ground_counts(uint32_t *asked, uint32_t *loaded) {
    *asked = __atomic_load_n(&asked_n, __ATOMIC_RELAXED), *loaded = __atomic_load_n(&loaded_n, __ATOMIC_RELAXED);
}

static uint64_t manager_of(uint64_t loader) {
    uint64_t scene = coop_object(loader) ? coop_get64(loader + 0x10) : 0;
    if (!coop_object(scene) || coop_get32(scene + 0x50) < 10) return 0;
    uint64_t modules = coop_get64(scene + 0x58), m = coop_object(modules) ? coop_get64(modules + 9 * 8) : 0;
    return coop_object(m) && coop_get64(m) == MAIN_AT(0x36d8ba0, 0x43913f0) ? m : 0;
}

static int ground_here(uint64_t manager) {
    char scene[16] = "";
    uint8_t depths = 0;
    uint64_t name = coop_get64(manager + 0x940);
    if (name) coop_get(name, scene, sizeof scene - 1);
    coop_get(manager + 0xb61, &depths, 1);
    return strcmp(scene, "MainField") ? COOP_GROUND_NONE : depths & 1 ? COOP_GROUND_DEPTHS : COOP_GROUND_SURFACE;
}

static const char *arg;   // the game reads a char * here
// The last names asked for and dropped, for a crash's report (coop_ground_recent).
static struct { char name[40]; char asked; uint64_t at; } recent[8];   // under lock
static unsigned recent_n;
static void note(const Piece *p, int asked) {
    plat_mutex_lock(&lock);
    unsigned i = recent_n++ % 8;
    snprintf(recent[i].name, sizeof recent[i].name, "%s", p->name), recent[i].asked = (char)asked, recent[i].at = plat_now_ms();
    plat_mutex_unlock(&lock);
}
size_t coop_ground_recent(char *out, size_t cap) {
    size_t n = 0;
    out[0] = 0;
    uint64_t now = plat_now_ms();
    plat_mutex_lock(&lock);
    for (unsigned k = 0; k < 8 && k < recent_n && n < cap; k++) {
        unsigned i = (recent_n - 1 - k) % 8;
        int w = snprintf(out + n, cap - n, "%s%s %s %.1f s ago", k ? "; " : "", recent[i].name, recent[i].asked ? "asked" : "dropped",
                         (double)(now - recent[i].at) / 1000.0);
        if (w < 0) break;
        n += (size_t)w;
    }
    plat_mutex_unlock(&lock);
    return n < cap ? n : cap - 1;
}

static void ask(Cpu *c, uint64_t m, const Piece *p) {
    note(p, 1);
    arg = p->name;
    rt_call(c, MAIN_AT(0x671140, 0xb1aba4), 5, m, (uint64_t)(uintptr_t)&arg, (uint64_t)-1, (uint64_t)-1, (uint64_t)p->depths);
}
static void drop(Cpu *c, uint64_t m, const Piece *p) {
    note(p, 0);
    arg = p->name;
    rt_call(c, MAIN_AT(0x1fcedd4, 0xb233ec), 2, m, (uint64_t)(uintptr_t)&arg);
}
static int is_loaded(Cpu *c, uint64_t m, const Piece *p) {
    arg = p->name;
    return (int)(rt_call(c, MAIN_AT(0x1fcf454, 0x85e858), 2, m, (uint64_t)(uintptr_t)&arg) & 1);
}

static void tell(const Piece *p, const char *what) {
    static int told;
    if (told < 300) told++, rt_log("ground: %s %s", p->name, what);
}

static Piece *need(const char *name, int depths, int game_has_it, uint64_t now) {
    Piece *p = NULL, *room = NULL;
    for (Piece *q = piece; q < piece + PIECES; q++) {
        if (q->state == FREE) { if (!room) room = q; }
        else if (!strcmp(q->name, name)) { p = q; break; }
    }
    if (!p) {
        if (game_has_it || !room) return NULL;
        p = room, held++;
        memset(p, 0, sizeof *p);
        snprintf(p->name, sizeof p->name, "%s", name);
        p->state = WANTED, p->depths = depths, p->cell[0] = p->cell[1] = -1;
    }
    p->need = game_has_it ? GAMES_OWN : NEEDED, p->needed_at = now;
    return p;
}

// The `n` cells along one axis that reach furthest around v: with an even n the nearer neighbour decides, as the game does.
typedef struct { int from, to; } Span;
static Span span(const Grid *g, int axis, float v, int n) {
    float cells = (v - (float)g->first[axis]) / (float)g->size[axis];
    int from = n & 1 ? (int)floorf(cells) - n / 2 : (int)floorf(cells + 0.5f) - n / 2, last = g->count[axis] - 1;
    Span s = {from < 0 ? 0 : from, from + n - 1 > last ? last : from + n - 1};
    return s;
}
static int within(Span s, int i) { return i >= s.from && i <= s.to; }

static int near_island(const Island *i, const float p[3]) {
    return p[0] > i->min_x - ISLAND_NEAR && p[0] < i->max_x + ISLAND_NEAR && p[2] > i->min_z - ISLAND_NEAR && p[2] < i->max_z + ISLAND_NEAR &&
           p[1] > i->min_y - ISLAND_NEAR && p[1] < i->max_y + ISLAND_NEAR;
}

static void need_around(const float pos[3], int depths, int cells, const Grid *g, const float mine[3], int my_depths, const Island *islands, int island_n, uint64_t now) {
    Span x = span(g, 0, pos[0], cells), z = span(g, 1, pos[2], cells);
    Span own_x = span(g, 0, mine[0], OWN_SPAN), own_z = span(g, 1, mine[2], OWN_SPAN);
    char name[64];
    for (int i = x.from; i <= x.to; i++)
        for (int j = z.from; j <= z.to; j++) {
            snprintf(name, sizeof name, "%s_%c-%d_X%d_Z%d", depths ? "MinusField" : "MainField", 'A' + i / 4, j / 4 + 1, i % 4, j % 4);
            Piece *p = need(name, depths, depths == my_depths && within(own_x, i) && within(own_z, j), now);
            if (p) p->cell[0] = i, p->cell[1] = j;
        }
    if (depths) return;
    for (const Island *i = islands; i < islands + island_n; i++) {
        char base[48] = "";
        if (!(i->max_x > i->min_x && i->max_z > i->min_z) || !near_island(i, pos) || !coop_get(i->name, base, sizeof base - 1) || !*base) continue;
        snprintf(name, sizeof name, "%s/%s", i->flags & 8 ? "Castle" : "Sky", base);
        Piece *p = need(name, 0, 0, now);
        if (p) p->is_island = 1, p->island = *i;
    }
}

static void release(Cpu *c, uint64_t m, Piece *p, const float mine[3]) {
    // an island this Link is near is the game's own by now: it has asked for it, or will
    int games = p->is_island && near_island(&p->island, mine);
    if (p->state != WANTED && !games) drop(c, m, p);
    tell(p, p->state == WANTED ? "not needed any more" : games ? "left to this game" : "dropped");
    p->state = FREE, held--;
}

void coop_ground_tick(Cpu *c, uint64_t loader) {
    static uint64_t manager, next;
    uint64_t now = plat_now_ms();
    if (now < next) return;
    next = now + PASS_MS;
    uint64_t m = manager_of(loader);
    if (!m) return;
    if (m != manager) {   // another scene: its manager knows none of the names
        rt_log("ground: the map collision manager is %#llx", (unsigned long long)m);
        manager = m, held = 0;
        memset(piece, 0, sizeof piece);
    }
    int here = ground_here(m), was = __atomic_exchange_n(&own, here, __ATOMIC_RELAXED);
    if (here != was) rt_log("ground: this game is on %s", here == COOP_GROUND_DEPTHS ? "the Depths" : here ? "the surface" : "another map");
    static int off = -1;
    if (off < 0) { const char *e = cfg_get("TOTK_PEER_GROUND"); off = e && *e == '0'; }
    if (off) return;

    struct { float pos[3]; int depths; } other[OTHERS];
    int n = 0;
    plat_mutex_lock(&lock);
    for (int i = 0; here && i < OTHERS; i++) {
        int ground = area[i].id ? ground_of(area[i].id - 1, now) : COOP_GROUND_NONE;
        if (!ground) continue;
        memcpy(other[n].pos, area[i].pos, sizeof other[n].pos), other[n++].depths = ground == COOP_GROUND_DEPTHS;
    }
    plat_mutex_unlock(&lock);
    if (!n && !held) return;

    Grid g;
    float mine[3];
    if (!coop_get(m + 0x18, &g, sizeof g) || !coop_get(m + 0x930, mine, sizeof mine) || g.size[0] <= 0 || g.size[1] <= 0 || g.count[0] <= 0 || g.count[1] <= 0 ||
        g.count[0] > 64 || g.count[1] > 64) return;
    static Island islands[ISLANDS];
    int island_n = (int)coop_get32(loader + 0x3d88);
    uint64_t list = coop_get64(loader + 0x3d90);
    if (island_n < 0 || island_n > ISLANDS || !coop_object(list) || !coop_get(list, islands, sizeof *islands * (size_t)island_n)) island_n = 0;
    for (Piece *p = piece; p < piece + PIECES; p++) p->need = UNWANTED;
    for (int i = 0; i < n; i++)
        need_around(other[i].pos, other[i].depths, n <= 2 ? 3 : 2, &g, mine, here == COOP_GROUND_DEPTHS, islands, island_n, now);

    // A piece nobody needs stays a moment longer, so that walking along a cell's edge does not load it over and over. A cell that
    // was asked for stays as long as it is one of the 4 x 4 the game loads around this Link: dropping its name let the game take it
    // away under him, and the bodies on it kept the shapes of memory given back (the host crashed so twice, 2026-12-27 00:52 and
    // 01:38, at speed 5, when player 1 had just moved on from where Link was going). It is let go once Link is past it.
    Span own_x = span(&g, 0, mine[0], OWN_SPAN), own_z = span(&g, 1, mine[2], OWN_SPAN);
    for (Piece *p = piece; p < piece + PIECES; p++) {
        int under_link = here && p->state != WANTED && !p->is_island && p->cell[0] >= 0 && p->depths == (here == COOP_GROUND_DEPTHS) &&
                         within(own_x, p->cell[0]) && within(own_z, p->cell[1]);
        if (p->state != FREE && !under_link && (p->need == GAMES_OWN || (p->need == UNWANTED && (!here || now - p->needed_at >= LINGER_MS))))
            release(c, m, p, mine);
    }

    static unsigned pass;
    int look = ++pass % 5 == 0, room = (int)coop_get32(m + 0xbd0) - SPARE;
    if (room > ASKS) room = ASKS;
    for (Piece *p = piece; p < piece + PIECES; p++) {
        if (p->need != NEEDED) continue;
        if (p->state == WANTED && room > 0) {
            if (p->is_island && is_loaded(c, m, p)) { p->state = LOADED; continue; }   // the game has it already
            ask(c, m, p);
            room--, p->state = ASKED, p->asked_at = now;
            __atomic_add_fetch(&asked_n, 1, __ATOMIC_RELAXED);
        } else if (look && p->state != WANTED) {
            int is = is_loaded(c, m, p);
            if (is && p->state == ASKED) p->state = LOADED, __atomic_add_fetch(&loaded_n, 1, __ATOMIC_RELAXED), tell(p, "loaded");
            else if (!is && (p->state == LOADED || now - p->asked_at >= RETRY_MS)) {   // the game let it go, or lost the request
                tell(p, p->state == LOADED ? "gone, asking again" : "did not come, asking again");
                p->state = WANTED;
            }
        }
    }
}
