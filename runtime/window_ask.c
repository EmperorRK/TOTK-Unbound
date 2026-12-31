#include <string.h>

#include "cfg.h"
#include "gfx_wsys.h"
#include "window_ask.h"

// 1 when the setting's text is another than in kept, which then has it
static int other_text(const char *name, char *kept, size_t cap) {
    const char *now = cfg_value(name);
    const int other = strncmp(now, kept, cap - 1) != 0;
    strncpy(kept, now, cap - 1);
    return other;
}

static struct {
    char size[32];       // the text of the size setting
    char span[64], area[16];   // and of those for a window over several monitors
    int full;
    int favourite;       // the fullscreen mode in use last: F11 goes back to it
} seen = {.favourite = GFX_FS_BORDERLESS};

WindowAsk window_ask_changes(void) {
    WindowAsk a = {.full = gfx_cfg_fullscreen()};
    gfx_cfg_window_size(&a.w, &a.h);
    a.size = other_text("TOTK_WINDOW_SIZE", seen.size, sizeof seen.size);
    a.span = other_text("TOTK_BORDERLESS_MONITORS", seen.span, sizeof seen.span);
    a.span |= other_text("TOTK_BORDERLESS_AREA", seen.area, sizeof seen.area);
    a.mode = a.full != seen.full;
    seen.full = a.full;
    if (a.full) seen.favourite = a.full;
    return a;
}

void window_ask_given(void) { window_ask_changes(); }

int window_ask_key(int full_now) {
    static const char *const text[] = {[GFX_FS_WINDOWED] = "0", [GFX_FS_BORDERLESS] = "1", [GFX_FS_EXCLUSIVE] = "exclusive"};
    const int to = full_now ? GFX_FS_WINDOWED : seen.favourite;
    cfg_set("TOTK_FULLSCREEN", text[to]);
    cfg_save();
    window_ask_given();   // an environment variable may outrank what was just set
    return to;
}
