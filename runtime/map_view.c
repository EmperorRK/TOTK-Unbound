// The map screen is the eui::Screen of layout AppMap_00 (runtime/menu_cursor.c menu_ui_open_screen); the full map is
// open when AppMenuOverlay_00 and AppMenuBG_00 are open with it (the Scope has AppMap_00 without AppMenuBG_00). Its
// fields, the same on 1.2.1 and 1.4.3, found by dumping the open map screen while scrolling, zooming and switching layers:
//   +0x2B0 u32  1 while a shrine's or temple's floor map is shown, 0 the world map
//   +0x2BC f32  zoom
//   +0x2C0 u32  layer: 0 Sky, 1 Surface, 2 Depths
//   +0x2C8 f32  x of the world point at the map's centre, +0x2CC the negated z
// A world point (x, z) lies on the map's 1920 x 1080 layout, centred, +y up, at 3 * zoom * (x - cx, -z - cy): all 1013
// icon panes of the map screen agreed with this within one layout unit through scrolling and zooming on 1.2.1.
#include "map_view.h"

#include <math.h>
#include <string.h>

#include "host.h"
#include "input.h"

#define VIEW_AT 0x2B0

uint64_t map_view_screen(void) {
    static const char *const full[] = {"AppMenuOverlay_00", "AppMap_00", "AppMenuBG_00"};
    return menu_ui_open_mask(full, 3) == 7 ? menu_ui_open_screen("AppMap_00") : 0;
}

int map_view_read(uint64_t screen, MapView *out) {
    struct { uint32_t floor_map, pad[2]; float zoom; uint32_t layer, pad2; float centre[2]; } v;
    _Static_assert(sizeof v == 0x20, "from +0x2B0 to the end of the centre");
    if (!screen || !mem_guest_readable(screen + VIEW_AT, sizeof v)) return 0;
    memcpy(&v, (const void *)(uintptr_t)(screen + VIEW_AT), sizeof v);
    if (v.layer > 2 || !(v.zoom > 0.05f && v.zoom < 50.f) || !isfinite(v.centre[0]) || !isfinite(v.centre[1])) return 0;
    *out = (MapView){v.floor_map != 0, (int)v.layer, v.zoom, v.centre[0], v.centre[1]};
    return 1;
}
