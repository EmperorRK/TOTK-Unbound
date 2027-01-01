// clang -std=gnu11 -Iruntime -I<folder with the build's layout.h> tests/glue_hide_test.c -o <out> && <out>
// Also run with -DVERSION_TEST=143. A made-up scene, no game data.
#include "../runtime/cpu.h"
#include "layout.h"
#undef MOD_MAIN_BASE
#define MOD_MAIN_BASE main_base
static unsigned long long main_base;
#include "../runtime/glue_hide.c"

#include <assert.h>
#include <stdio.h>

#ifndef VERSION_TEST
#define VERSION_TEST 121
#endif
const int rt_game_version = VERSION_TEST;
static int hide, in_ultrahand = 1;
static uint64_t scene[0x130 / 8], drawing[0xd00 / 8], glue[2], other[2], scene_at, scene_at_at;

int cfg_bool(const char *name) { return !strcmp(name, "TOTK_GLUE_HIDE") ? hide : in_ultrahand; }
const char *cfg_get(const char *name) { (void)name; return NULL; }
int plat_mutex_trylock(PlatMutex *m) { (void)m; return 1; }
void plat_mutex_unlock(PlatMutex *m) { (void)m; }
void rt_log(const char *fmt, ...) { (void)fmt; }
int mem_guest_readable(uint64_t a, uint64_t n) { (void)n; return a != 0; }

static void ability(int a) { ((uint8_t *)drawing)[DRAWING_ABILITY] = (uint8_t)a; }
static uint32_t flags(uint64_t *renderer) { return (uint32_t)renderer[1]; }

int main(void) {
    scene_at = (uintptr_t)scene, scene_at_at = (uintptr_t)&scene_at;
    main_base = VERSION_TEST == 121 ? (uintptr_t)&scene_at_at - 0x462E188 : (uintptr_t)&scene_at - 0x3A6B2C0;
    scene[SCENE_DRAWING / 8] = (uintptr_t)drawing;
    drawing[DRAWING_GLUE / 8] = (uintptr_t)glue;
    glue[1] = other[1] = 0x21;

    glue_hide_guest();
    assert(flags(glue) == 0x21);                   // off: nothing is touched
    hide = 1, glue_hide_guest();
    assert(flags(glue) == 0x121);                  // only the one bit
    ability(ABILITY_ULTRAHAND), glue_hide_guest();
    assert(flags(glue) == 0x21);                   // back while Ultrahand is in use
    in_ultrahand = 0, glue_hide_guest();
    assert(flags(glue) == 0x121);
    in_ultrahand = 1, ability(6), glue_hide_guest();
    assert(flags(glue) == 0x121);                  // Autobuild is not Ultrahand
    hide = 0, glue_hide_guest();
    assert(flags(glue) == 0x21);

    hide = 1, glue[1] = 0x20, glue_hide_guest();
    assert(flags(glue) == 0x20);                   // a renderer that is not set up yet
    glue[1] = 0x121, glue_hide_guest();
    hide = 0, glue_hide_guest();
    assert(flags(glue) == 0x121);                  // the game's own bit stays

    glue[1] = 0x21, hide = 1, glue_hide_guest();
    drawing[DRAWING_GLUE / 8] = (uintptr_t)other;
    glue_hide_guest();
    assert(flags(other) == 0x121);                 // another scene's renderer
    scene_at = 0, glue_hide_guest();               // no scene: nothing to read
    puts("glue_hide_test: passed");
}
