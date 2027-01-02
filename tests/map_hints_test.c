// Unit tests for Purah Pad map collectible hints (runtime/map_hints.c).
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "input_map.h"
#include "map_hints.h"
#include "../runtime/map_hints.c"   // its flag lookup and its marks are tested here too
#include "../runtime/map_view.c"

// Minimal runtime stubs for standalone unit testing.
const int rt_game_version = 121;
static const char *hints = "off";
const char *cfg_value(const char *k) { (void)k; return hints; }
int cfg_bool(const char *k) { (void)k; return 1; }
static int readable;
static uint32_t screen[0x1000 / 4];   // the map's own object
int mem_guest_readable(uint64_t a, size_t n) { (void)n; return readable || a - (uint64_t)(uintptr_t)screen < sizeof screen; }
void rt_log(const char *fmt, ...) { (void)fmt; }
static int map_open;
unsigned menu_ui_open_mask(const char *const *names, unsigned n) { (void)names; return map_open ? (1u << n) - 1 : 0; }
uint64_t menu_ui_open_screen(const char *name) { (void)name; return map_open ? (uint64_t)(uintptr_t)screen : 0; }
static uint64_t focus;
int menu_ui_focus(char *name, size_t n, uint64_t *node) { (void)n; name[0] = 0; *node = focus; return focus != 0; }
static int mirrored;
int mirror_world_on(void) { return mirrored; }
int plat_exe_path(char *out, size_t n) { snprintf(out, n, "x/totk.exe"); return 1; }
static const char *list;      // the companion's file, NULL for none
static int64_t list_time;
static int list_reads;
int plat_fs_mtime(const char *path, int64_t *t) { assert(!strcmp(path, "x/build-cache/map-hints.txt")); *t = list_time; return list != NULL; }
uint8_t *plat_file_read(const char *path, uint64_t *size) {
    (void)path;
    if (!list) return NULL;
    list_reads++;
    *size = strlen(list);
    uint8_t *text = malloc(*size + 1);
    memcpy(text, list, *size + 1);
    return text;
}
static uint64_t now_ns = 1000000000ull;
uint64_t plat_now_ns(void) { return now_ns; }
void plat_mutex_lock(PlatMutex *m) { (void)m; }
void plat_mutex_unlock(PlatMutex *m) { (void)m; }

// The game's flag tables: a flag is found past its first slot and around the end, an unknown one or a bad index is not.
static void flag_lookup(void) {
    static uint8_t values[3 * BOOL_STRIDE], mgr[0x40];
    uint32_t keys[8] = {8, 2, 0, 0, 6, 1, 3, 9};   // capacity 4; 8 belongs in slot 0, 6 in slot 2, 3 in slot 3
    uint32_t count = 3, capacity = 4;
    uint64_t v = (uint64_t)(uintptr_t)values, k = (uint64_t)(uintptr_t)keys, m = (uint64_t)(uintptr_t)mgr;
    memcpy(mgr + 0x10, &count, 4);
    memcpy(mgr + 0x18, &v, 8);
    memcpy(mgr + 0x20, &k, 8);
    memcpy(mgr + 0x2C, &capacity, 4);
    values[2 * BOOL_STRIDE + BOOL_VALUE] = 1;
    FlagTable t = flag_table(m, GMD_BOOLS, BOOL_STRIDE, BOOL_VALUE);
    assert(!flag_value(&t, 8));   // memory that cannot be read
    readable = 1;
    t = flag_table(m, GMD_BOOLS, BOOL_STRIDE, BOOL_VALUE);
    assert(flag_value(&t, 8) && *flag_value(&t, 8) == 1);
    assert(flag_value(&t, 6) && *flag_value(&t, 6) == 0);
    assert(!flag_value(&t, 3));    // its index is past the values
    assert(!flag_value(&t, 4) && !flag_value(&t, 5) && !flag_value(&t, 0));
    keys[0] = 7, keys[1] = 2;     // 7 belongs in slot 3, which is taken: it lies in slot 0
    assert(flag_value(&t, 7) && *flag_value(&t, 7) == 1);
    keys[2] = 9, keys[3] = 0;     // a full table ends too
    assert(!flag_value(&t, 10));
    readable = 0;
}

// The list is read again only when it was written since, what was found stays marked, and a new list shows nothing
// before it is marked. In the mirrored world the places lie at the other side.
static void list_and_marks(void) {
    MapHintDot dots[4];
    float alpha;
    int mode;
    assert(!map_hints_available() && list_reads == 0);
    list = "K S 0 100 50 B 11 One\nK S 0 200 -50 B 12 Two\n", list_time = 1000, now_ns += 4000000000ull;
    assert(map_hints_available() && list_reads == 1 && nitems == 2);
    hints = "exact", held = 1, map_screen = (uint64_t)(uintptr_t)screen;
    const float zoom = 1.f, middle[2] = {20, 10};
    const uint32_t surface = 1;
    memcpy((char *)screen + 0x2BC, &zoom, 4), memcpy((char *)screen + 0x2C0, &surface, 4), memcpy((char *)screen + 0x2C8, middle, 8);
    items[0].layer = items[1].layer = 1;
    for (int i = 0; i < 5; i++) now_ns += 100000000ull, assert(map_hints_snapshot(&mode, &alpha, dots, 4, NULL, 0, NULL) == 0);
    assert(alpha == 1.f);
    done_flags[0] = 1, unmarked = 0;   // as refresh_states leaves it
    for (int i = 0; i < 5; i++) now_ns += 4000000000ull, assert(map_hints_available());
    assert(list_reads == 1 && done_flags[0] && !unmarked);
    for (mirrored = 0; mirrored < 2; mirrored++) {
        assert(map_hints_snapshot(&mode, &alpha, dots, 4, NULL, 0, NULL) == 1);
        assert(dots[0].lx == (mirrored ? -540.f : 540.f) && dots[0].ly == 120.f && !strcmp(dots[0].label, "Two"));
    }
    mirrored = 0;
    list_time++, now_ns += 4000000000ull;
    assert(map_hints_available() && list_reads == 2 && unmarked);
    assert(map_hints_snapshot(&mode, &alpha, dots, 4, NULL, 0, NULL) == 0);
    list = NULL, now_ns += 4000000000ull;
    assert(!map_hints_available());
    hints = "off", held = 0, map_screen = 0, fade_alpha = 0, last_fade_ms = 0;
    memset(screen, 0, sizeof screen);
}

int main(void) {
    flag_lookup();
    list_and_marks();
    // Fuzzy offset is deterministic, never dead-center, and stays strictly inside radius.
    const float R = 120.0f;
    float ox1 = 0, oz1 = 0, ox2 = 0, oz2 = 0;
    map_hints_fuzzy_offset(0x123456789ABCDEF0ull, R, &ox1, &oz1);
    map_hints_fuzzy_offset(0x123456789ABCDEF0ull, R, &ox2, &oz2);
    assert(ox1 == ox2 && oz1 == oz2);
    for (uint64_t i = 1; i <= 500; i++) {
        float dx = 0, dz = 0;
        map_hints_fuzzy_offset(i * 0x9E3779B97F4A7C15ull, R, &dx, &dz);
        float d = hypotf(dx, dz);
        assert(d >= 0.149f * R && d <= 0.651f * R);
    }

    // Off by default -> map_hints_live() == 0 and snapshot returns 0.
    assert(map_hints_live() == 0);
    int mode = -1;
    float alpha = -1.0f;
    MapHintDot dots[4];
    assert(map_hints_snapshot(&mode, &alpha, dots, 4, NULL, 0, NULL) == 0);
    assert(mode == MH_MODE_OFF);
    assert(alpha == 0.0f);

    // The map closed or the hints off: every press goes to the game as it is.
    const uint64_t down = 1ull << B_DOWN, other = 1ull << B_A;
    assert(map_hints_buttons(down | other, 1000) == (down | other));
    assert(map_hints_buttons(0, 1010) == 0);
    hints = "exact", map_open = 1, now_ns += 1000000000ull;
    map_hints_guest(NULL);
    // A short press: held back, then given for a moment after the button is let go. Other buttons are never touched.
    assert(map_hints_buttons(down | other, 2000) == other);
    assert(map_hints_buttons(down, 2100) == 0 && !map_hints_live());
    assert(map_hints_buttons(0, 2120) == down);
    assert(map_hints_buttons(0, 2180) == down);
    assert(map_hints_buttons(0, 2200) == 0);
    // A long one: the hints, and nothing for the game, also after it.
    assert(map_hints_buttons(down, 3000) == 0);
    assert(map_hints_buttons(down, 3300) == 0 && map_hints_live());
    assert(map_hints_buttons(0, 3400) == 0 && !map_hints_live());
    assert(map_hints_buttons(0, 3420) == 0);
    // The map closes under a long press: the hints go, and the press that began on the map no longer counts as one.
    assert(map_hints_buttons(down, 4000) == 0);
    map_open = 0, now_ns += 1000000000ull;
    map_hints_guest(NULL);
    assert(map_hints_buttons(down, 4300) == down && !map_hints_live());
    // A press that began before the map opened stays the game's until it ends.
    map_open = 1, now_ns += 1000000000ull;
    map_hints_guest(NULL);
    assert(map_hints_buttons(down, 4400) == down && !map_hints_live());
    assert(map_hints_buttons(0, 4500) == 0);
    // Hero's Path, the stamp list and the sensor's list keep their D-pad; back on the plain map the hints work again.
    static const struct { uint32_t path, under_cursor; uint64_t focus; } busy[] = {{1, 0, 0}, {0, 12, 0x2000}, {0, 1, 0x2000}};
    for (int i = 0; i < 3; i++) {
        uint64_t t = 5000 + 1000 * (uint64_t)i;
        screen[0xBF4 / 4] = busy[i].path, screen[0x308 / 4] = busy[i].under_cursor, focus = busy[i].focus, now_ns += 1000000000ull;
        map_hints_guest(NULL);
        assert(map_hints_buttons(down, t) == down);
        assert(map_hints_buttons(down, t + 400) == down && !map_hints_live());
        assert(map_hints_buttons(0, t + 500) == 0);
    }
    focus = 0;
    // ... whatever is under the cursor, which the player moves: nothing, Link, a stamp.
    for (uint32_t i = 0, under[] = {0, 1, 12}; i < 3; i++) {
        uint64_t t = 9000 + 1000 * (uint64_t)i;
        screen[0x308 / 4] = under[i], now_ns += 1000000000ull;
        map_hints_guest(NULL);
        assert(map_hints_buttons(down, t) == 0);
        assert(map_hints_buttons(down, t + 300) == 0 && map_hints_live());
        assert(map_hints_buttons(0, t + 400) == 0);
    }

    puts("map_hints_test: all checks passed");
    return 0;
}
