// Fog of war on the Purah Pad's map (MAP_FOG, percent, 0 = off): the parts of a map layer the player has never been near
// are shaded, also where a Skyview Tower has already drawn the map. Going there clears them.
//
// Where the player has been is the game's own Hero's Path: GameData keeps an int with the place of the newest point and
// an array of 153,600 packed points, which the game saves as footprint.sav (docs/map-feature-audit.md, "Hero Path").
// They are read from the running game each time the map opens and once a second while it is open, so the fog always
// belongs to the save that is loaded, old saves come with what they had, and nothing is stored of our own. A full array
// (256 hours of play) starts to lose its oldest points, and the fog comes back where only those had been.
//
// fog_mask.c turns the points into a picture; vk_map_fog.c shades the map with it, under the game's icons.
#include "map_fog.h"

#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "game_flags.h"
#include "host.h"
#include "map_view.h"
#include "platform/platform.h"

#define H_NEWEST 149471811u
#define H_POINTS 636271612u
#define MAX_POINTS (1u << 20)

static PlatMutex lock = PLAT_MUTEX_INIT;
static FogMask *mask;              // under lock
static uint32_t *points, *fresh;   // what the mask was made from, and room to read them again (input thread)
static uint32_t npoints, room;
static volatile uint64_t map_screen;   // the map screen while the world map is open, else 0

// The points oldest first, into fresh; how many, or -1 when the game holds none to read.
static int read_points(void) {
    uint64_t manager = game_flags_manager();
    int32_t newest = -1;
    uint32_t count = 0;
    uint64_t at = game_flag_read_uints(manager, H_POINTS, &count);
    if (!at || !count || count > MAX_POINTS || !game_flag_read_int(manager, H_NEWEST, &newest)) return -1;
    if (newest < 0 || (uint32_t)newest >= count) return 0;
    if (count > room) {
        free(points), free(fresh);
        points = malloc(count * sizeof *points), fresh = malloc(count * sizeof *fresh);
        npoints = 0, room = points && fresh ? count : 0;
        if (!room) return -1;
    }
    uint32_t head = (uint32_t)newest + 1, tail = count - head, after = 0;
    if (tail && !plat_mem_read(at + 4ull * head, &after, 4)) return -1;
    if (!after) tail = 0;   // not full yet: nothing lies behind the newest point
    if ((tail && !plat_mem_read(at + 4ull * head, fresh, 4ull * tail)) || !plat_mem_read(at, fresh + tail, 4ull * head)) return -1;
    return (int)(tail + head);
}

static void take_points(void) {
    int n = read_points();
    static int told;
    if (n < 0) {
        if (!told) rt_log("map fog: the game holds no Hero's Path here; the map stays as it is"), told = 1;
        return;
    }
    // More of the same path, or another save's: then from the start.
    int more = npoints && (uint32_t)n >= npoints && !memcmp(points, fresh, npoints * sizeof *points);
    if (more && (uint32_t)n == npoints) return;
    plat_mutex_lock(&lock);
    if (!mask) mask = calloc(1, sizeof *mask);
    if (mask) {
        if (!more) fog_mask_clear(mask), npoints = 0;
        fog_mask_add(mask, fresh + npoints, (uint32_t)n - npoints);
    }
    plat_mutex_unlock(&lock);
    if (!more) rt_log("map fog: %d points of the Hero's Path", n);
    memcpy(points + npoints, fresh + npoints, ((uint32_t)n - npoints) * sizeof *points);
    npoints = (uint32_t)n;
}

void map_fog_poll(void) {
    static uint64_t looked, taken;
    uint64_t now = plat_now_ms();
    if (now - looked < 50) return;
    looked = now;
    uint64_t screen = cfg_int("TOTK_MAP_FOG") > 0 ? map_view_screen() : 0;
    if (screen && (!map_screen || now - taken > 1000)) take_points(), taken = now;
    map_screen = screen;
}

int map_fog_live(void) { return map_screen != 0; }

int map_fog_picture(uint32_t *changes, uint8_t out[FOG_LAYERS][FOG_H][FOG_W]) {
    int changed = 0;
    plat_mutex_lock(&lock);
    if (mask && mask->changes != *changes) {
        memcpy(out, mask->seen, sizeof mask->seen);
        *changes = mask->changes;
        changed = 1;
    }
    plat_mutex_unlock(&lock);
    return changed;
}

int map_fog_view(MapFogView *out) {
    MapView v;
    if (!npoints || !map_view_read(map_screen, &v) || v.floor_map) return 0;
    float strength = (float)cfg_int("TOTK_MAP_FOG") / 100.f;
    *out = (MapFogView){v.layer, 3.f * v.zoom, v.cx, -v.cy, strength < 0 ? 0 : strength > 1 ? 1 : strength};
    return strength > 0;
}
