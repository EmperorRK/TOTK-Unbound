// With SDL_VIDEO_DRIVER=dummy, exercise the real software renderer and events without a desktop or game.
#include <assert.h>
#include <stdio.h>
#include "host.h"
#include "input_sdl.h"
#include "loadwin_panel.h"
#include "loadwin_sdl.h"
#include "platform/platform.h"
#include "ui_text.h"

static int views, opens, saves, closed, gone;
const char rt_port_label[] = "test";
const char *ui_text_in(const char *lang, UiTextId id) {
    assert(!strcmp(lang, "en"));
    return id == UI_LW_STAGE_MOD_MERGE ? "Merging mods" : "test";
}
void lw_view(LwView *v) {
    views++;
    *v = (LwView){.elapsed_s = 42, .at = {.stage = LW_MOD_MERGE, .done = 12, .total = 24, .share = 0.5,
        .op = "Checking pack contents", .stalled = 1, .stall_stage = LW_MOD_MERGE, .stall_for_s = 31}};
}
int lw_open_log(void) { return ++opens; }
int lw_save_diagnostic(void) { return ++saves; }
void lw_closed(int player) { assert(!player); closed++; }
int gfx_sdl_ready(void) { return SDL_Init(SDL_INIT_VIDEO); }
void gfx_window_sdl_run(void (*fn)(void *), void *arg) { fn(arg); }
void plat_event_init(PlatEvent *e, int manual, int set) { (void)e; assert(manual && !set); }
void plat_event_set(PlatEvent *e) { (void)e; gone++; }
void plat_event_wait(PlatEvent *e) { (void)e; assert(gone); }
uint32_t plat_thread_id(void) { return 7; }

int main(void) {
    assert(!lw_panel_open(1));
    assert(lw_panel_open(0) && lw_panel_is_me() && views == 1);
    int n = 0;
    SDL_Window **windows = SDL_GetWindows(&n);
    assert(n == 1 && SDL_GetRenderer(windows[0]));
    SDL_WindowID id = SDL_GetWindowID(windows[0]);
    SDL_free(windows);
    SDL_Event e = {.button = {.type = SDL_EVENT_MOUSE_BUTTON_DOWN, .windowID = id + 1,
                              .button = SDL_BUTTON_LEFT, .x = 100, .y = 290}};
    assert(!lw_sdl_event(&e) && !opens);
    e.button.windowID = id;
    assert(lw_sdl_event(&e) && opens == 1);
    e.button.x = 480;
    assert(lw_sdl_event(&e) && saves == 1);
    lw_panel_raise();
    lw_sdl_tick();
    assert(views == 2 && !closed);
    lw_panel_leave();
    lw_sdl_tick();
    lw_panel_wait();
    assert(gone == 1 && closed == 1 && !SDL_GetWindowFromID(id));
    assert(lw_sdl_event(&e) && saves == 1);
    SDL_Quit();
    puts("SDL startup panel ok");
    return 0;
}
