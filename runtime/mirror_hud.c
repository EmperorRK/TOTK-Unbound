// The mirrored world on the HUD. The picture is mirrored before the HUD is drawn (vk_post.c), so what the HUD shows at a
// place of the world has to go to that place's mirrored side: enemies' life bars and alerts, speech bubbles, item names,
// the lock-on and aiming marks, the stamina wheel beside Link, and the minimap and the map with their icons, cursor,
// north mark and arrows. Their texts stay readable, and the rest of the HUD stays where it is.
//
// The game gives each such marker a place in its layout; here its pane's transform is reflected inside its parent
// (mirror_hud_reflect), right after the game computed it (the hooks are ui_layout.c's). The pane's own values are never
// written. The land of both maps is one picture, drawn elsewhere and shown by one pane, so that one is simply flipped.
// The line of Hero's Path is no pane either: ui_layout.c mirrors its corners as the game adds them (mirror_hud_line).
#include "mirror_hud.h"

#include <stdatomic.h>
#include <string.h>

#include "host.h"
#include "input.h"
#include "mirror_world.h"
#include "platform/platform.h"

enum { PANE_PARENT = 0x18, PANE_NAME = 0xb0 };
enum { LOOK_MS = 15, AGAIN_MS = 500 };
// SELF: the pane. KIDS: the panes right below it, which the game adds and removes. ICONS: itself, those and theirs: the
// map's icons hang below one group per kind. FLIP: the picture it shows.
enum { SELF = 1, KIDS = 2, ICONS = 4, FLIP = 8 };

static const struct { const char *layout, *part, *pane; int what; } wanted[] = {
    {"EnemyInfo_00", NULL, "RootPane", KIDS},
    {"BalloonMessage_00", NULL, "RootPane", KIDS},
    {"AttentionBalloon_00", NULL, "N_PosRoot_00", SELF},
    {"AttentionLockOn_00", NULL, "N_InOut_00", SELF},
    {"AttentionLockOn_00", NULL, "N_PosRoot_00", SELF},
    {"Pointer_00", NULL, "N_Arrow_00", SELF},
    {"Pointer_00", NULL, "N_WeaponThrow_00", SELF},
    {"Pointer_00", NULL, "N_App_00", SELF},
    {"PlayerStatus3D_00", NULL, "N_StaminaGauge_00", SELF},
    {"PlayerStatus3D_00", NULL, "N_WeaponStatusWindow_00", KIDS},
    {"HorseGauge_00", NULL, "N_InOut_00", SELF},
    {"PlacementShopInfo_00", NULL, "N_ShopInfo_00", SELF},
    {"AppMap_00", NULL, "P_MapCapture_00", FLIP},
    {"AppMap_00", NULL, "P_MapCaptureBlur_00", FLIP},
    {"AppMap_00", NULL, "P_MapCaptureBlur_01", FLIP},
    {"AppMap_00", NULL, "P_MapCaptureBlur_02", FLIP},
    {"AppMap_00", NULL, "P_MapCaptureBlur_03", FLIP},
    {"AppMap_00", "Pa_MapIcon_00", "N_IconSRRoot_00", SELF},
    {"AppMap_00", "Pa_MapIcon_00", "N_IconTRoot_00", ICONS},
    {"AppMap_00", NULL, "N_IconArea_00", KIDS},
    {"AppMap_00", NULL, "N_MapSR_00", SELF},
    {"AppMap_00", NULL, "N_MapT_00", SELF | KIDS},
    {"AppMap_00", NULL, "Pa_Cursor_00", SELF},
    {"AppMap_00", NULL, "Pa_CursorDLC_00", SELF},
    {"AppMap_00", "Pa_North_00", "N_North_00", SELF},
    {"AppMap_00", "Pa_North_00", "N_Rotate_00", SELF},
    {"AppMap_00", "Pa_PlayerNavi_00", "N_Pos_00", SELF},
};
enum { N = sizeof wanted / sizeof *wanted };

static _Atomic uint64_t at[N];        // the panes, 0 not found
static _Atomic uint64_t map_root;     // AppMap_00's root pane
static atomic_int ever;               // it was on once: panes hidden since then may still hold a mirrored matrix

int mirror_hud_active(void) { return atomic_load_explicit(&ever, memory_order_relaxed); }

void mirror_hud_frame(void) {
    static uint64_t next, again, root_of[N];
    if (mirror_world_on()) atomic_store(&ever, 1);
    uint64_t now = plat_now_ms();
    if (!mirror_hud_active() || now < next) return;
    next = now + LOOK_MS;
    int retry = now >= again;
    if (retry) again = now + AGAIN_MS;
    menu_ui_look();
    uint64_t root = 0;
    for (int i = 0; i < N; i++) {
        if (!i || strcmp(wanted[i].layout, wanted[i - 1].layout)) root = menu_ui_pane(wanted[i].layout, "RootPane");
        if (!strcmp(wanted[i].layout, "AppMap_00")) atomic_store(&map_root, root);
        if (root == root_of[i] && (atomic_load(&at[i]) || !retry)) continue;
        root_of[i] = root;
        atomic_store(&at[i], root ? menu_ui_pane_below(root, wanted[i].part, wanted[i].pane) : 0);
    }
}

static uint64_t parent_of(uint64_t pane) { return pane ? *(const uint64_t *)(uintptr_t)(pane + PANE_PARENT) : 0; }

// Link's arrow on the map and the minimap turns inside its icon, which lies too deep and too variable to be found before.
static int player_turn(uint64_t pane) {
    const char *name = (const char *)(uintptr_t)(pane + PANE_NAME);
    if (memcmp(name, "N_Player", 8) || memcmp(name + 8, "Rotate", 6)) return 0;
    uint64_t map = atomic_load_explicit(&map_root, memory_order_relaxed), p = pane;
    for (int i = 0; i < 20 && p; i++, p = parent_of(p))
        if (p == map) return 1;
    return 0;
}

// What happens to this pane: SELF, FLIP or 0. Runs for every visible pane while the mirrored world is on.
static int kind_of(uint64_t pane) {
    uint64_t up = parent_of(pane), up2 = parent_of(up);
    for (int i = 0; i < N; i++) {
        uint64_t p = atomic_load_explicit(&at[i], memory_order_relaxed);
        int what = wanted[i].what;
        if (!p) continue;
        if (p == pane && what != KIDS) return what == FLIP ? FLIP : SELF;
        if (p == up && what & (KIDS | ICONS)) return SELF;
        if (p == up2 && what == ICONS) return SELF;
    }
    return player_turn(pane) ? SELF : 0;
}

int mirror_hud_has(uint64_t pane) { return mirror_hud_active() && kind_of(pane); }

void mirror_hud_step(uint64_t pane, const float *parent, float *m) {
    if (!mirror_hud_active() || !mirror_world_on()) return;
    int kind = kind_of(pane);
    if (kind == SELF) mirror_hud_reflect(parent, m);
    else if (kind == FLIP) mirror_hud_flip(m);
}
