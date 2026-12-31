// Hidden glue (TOTK_GLUE_HIDE and TOTK_GLUE_IN_ULTRAHAND, Quality of life): the green glue between the parts of a build is
// not drawn, so the build looks like one piece. With the second switch the glue is drawn while Ultrahand is in use.
//
// One renderer of the game draws all glue (set up in 1.2.1 main+0xc8a62c, 1.4.3 main+0xb907b0). It draws only while bit 0
// of its flags is on and bit 8 is off (1.2.1 main+0xae2230), so bit 8 is set here to hide the glue. The joints belong to
// the physics bodies of the parts and never look at it: a build holds and comes apart as before.
//
// The renderer belongs to the scene's drawing, which also keeps which ability is on screen in one byte. The game's
// behaviours read that byte with QueryGenericGetSpecialPowerRenderingMode (1.2.1 main+0x29ac474, 1.4.3 main+0x2645054).
#include "glue_hide.h"

#include <string.h>

#include "cfg.h"
#include "cpu.h"
#include "host.h"
#include "layout.h"
#include "platform/platform.h"

enum {
    SCENE_DRAWING = 0x128, DRAWING_GLUE = 0xb08, DRAWING_ABILITY = 0xc99,
    ABILITY_ULTRAHAND = 1,
    GLUE_FLAGS = 8, GLUE_READY = 1, GLUE_HIDDEN = 0x100,
};

static PlatMutex lock = PLAT_MUTEX_INIT;   // more than one game thread reads the pad
static uint64_t hidden;                    // the renderer whose bit was set here, so to be cleared again

int glue_hide_supported(void) { return rt_game_version == 121 || rt_game_version == 143; }

static uint64_t read_ptr(uint64_t a) { return a >= 0x10000 && !(a & 7) && mem_guest_readable(a, 8) ? LD64(a) : 0; }

// TOTK_GLUE_HIDE_LOG=1 (environment only): each change of the ability or of the glue
static void trace(int ability, int off) {
    static int log = -1, was = -1, had = -1;
    if (log < 0) { const char *v = cfg_get("TOTK_GLUE_HIDE_LOG"); log = v && !strcmp(v, "1"); }
    if (!log || (was == ability && had == off)) return;
    was = ability, had = off;
    rt_log("glue: ability %d, %s", ability, off ? "hidden" : "drawn");
}

void glue_hide_guest(void) {
    int want = cfg_bool("TOTK_GLUE_HIDE");
    if ((!want && !hidden) || !glue_hide_supported() || !plat_mutex_trylock(&lock)) return;
    // 1.2.1 reaches the scene through a pointer to the variable, 1.4.3 reads the variable itself
    uint64_t scene = rt_game_version == 121 ? read_ptr(read_ptr(MOD_MAIN_BASE + 0x462E188)) : read_ptr(MOD_MAIN_BASE + 0x3A6B2C0);
    uint64_t drawing = scene ? read_ptr(scene + SCENE_DRAWING) : 0, glue = drawing ? read_ptr(drawing + DRAWING_GLUE) : 0;
    if (hidden != glue) hidden = 0;   // another scene has a renderer of its own
    if (glue && mem_guest_readable(glue + GLUE_FLAGS, 4) && mem_guest_readable(drawing + DRAWING_ABILITY, 1)) {
        int ability = LD8(drawing + DRAWING_ABILITY);
        int hide = want && !(ability == ABILITY_ULTRAHAND && cfg_bool("TOTK_GLUE_IN_ULTRAHAND"));
        uint32_t flags = LD32(glue + GLUE_FLAGS);
        if (hide && (flags & GLUE_READY) && !(flags & GLUE_HIDDEN)) ST32(glue + GLUE_FLAGS, flags | GLUE_HIDDEN), hidden = glue;
        else if (!hide && hidden) ST32(glue + GLUE_FLAGS, flags & ~GLUE_HIDDEN), hidden = 0;
        trace(ability, hidden != 0);
    }
    plat_mutex_unlock(&lock);
}
