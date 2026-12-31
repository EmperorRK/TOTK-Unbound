// Unit tests for Purah Pad map collectible hints (runtime/map_hints.c).
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "input_map.h"
#include "map_hints.h"

// Minimal runtime stubs for standalone unit testing.
int rt_game_version = 121;
static const char *hints = "off";
const char *cfg_value(const char *k) { (void)k; return hints; }
int cfg_bool(const char *k) { (void)k; return 1; }
int mem_guest_readable(uint64_t a, size_t n) { (void)a; (void)n; return 0; }
uint64_t rt_call(struct Cpu *c, uint64_t fn, int n, ...) { (void)c; (void)fn; (void)n; return 0; }
void rt_log(const char *fmt, ...) { (void)fmt; }
static int map_open;
unsigned menu_ui_open_mask(const char *const *names, unsigned n) { (void)names; return map_open ? (1u << n) - 1 : 0; }
uint64_t menu_ui_open_screen(const char *name) { (void)name; return map_open ? 0x1000 : 0; }
int plat_exe_path(char *out, size_t n) { (void)out; (void)n; return 0; }
uint8_t *plat_file_read(const char *path, uint64_t *size) { (void)path; (void)size; return NULL; }
static uint64_t now_ns = 1000000000ull;
uint64_t plat_now_ns(void) { return now_ns; }
void plat_mutex_lock(void *m) { (void)m; }
void plat_mutex_unlock(void *m) { (void)m; }

int main(void) {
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

    puts("map_hints_test: all checks passed");
    return 0;
}
