// The mirrored world's setting and its controls: see mirror_world.h.
#include "mirror_world.h"

#include "cfg.h"
#include "input.h"

int mirror_world_on(void) {
    static uint64_t known;   // the settings' version + 1, and the answer in bit 0: one value, so it is never half new
    uint64_t version = (uint64_t)cfg_version() + 1, k = __atomic_load_n(&known, __ATOMIC_RELAXED);
    if (k >> 1 != version) {
        k = version << 1 | (cfg_bool("TOTK_MIRROR_WORLD") != 0);
        __atomic_store_n(&known, k, __ATOMIC_RELAXED);
    }
    return (int)(k & 1);
}

int mirror_world_steers(void) { return mirror_world_on() && !menu_ui_over(); }

static int32_t other_way(int32_t v) { return v <= -32767 ? 32767 : -v; }   // -32768 has no counterpart

void mirror_world_pad(int32_t left[2], int32_t right[2]) {
    if (!mirror_world_steers()) return;
    left[0] = other_way(left[0]);
    right[0] = other_way(right[0]);
}

// Reflection at the plane between left and right, on the controller's axes (x right, y to the top, z out of its face) and
// on the world's. A direction loses its x part's sign, a turn keeps the one about x and loses the other two, and the
// attitude R becomes F R F with F = diag(-1, 1, 1).
void mirror_world_motion(MotionState *s, int count) {
    if (!mirror_world_steers()) return;
    for (int i = 0; i < count; i++, s++) {
        s->acc[0] = -s->acc[0];
        for (int k = 1; k < 3; k++) {
            s->gyro[k] = -s->gyro[k];
            s->angle[k] = -s->angle[k];
            s->dir[k] = -s->dir[k];
            s->dir[3 * k] = -s->dir[3 * k];
        }
    }
}
