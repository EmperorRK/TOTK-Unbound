// Draw on the existing SDL video thread, independently of Vulkan and the boot workers. Like textentry_sdl.c,
// use SDL's built-in ASCII font so a first start needs neither installed fonts nor a working graphics driver.
#include <stdio.h>
#include <stdlib.h>

#include "host.h"
#include "input_sdl.h"
#include "loadwin_panel.h"
#include "loadwin_sdl.h"
#include "platform/platform.h"
#include "ui_text.h"

enum { WIDTH = 352, HEIGHT = 170, ZOOM = 2, TOP = 133, BUTTON_H = 24 };
static const SDL_FRect buttons[] = {{16, TOP, 132, BUTTON_H}, {158, TOP, 178, BUTTON_H}};
static struct {
    SDL_Window *window;
    SDL_WindowID id;
    SDL_Renderer *renderer;
    PlatEvent gone;
    uint32_t thread;
    int leave, failed;
    Uint64 next, until;
    const char *result;
} panel;

static void colour(uint32_t rgb) {
    SDL_SetRenderDrawColor(panel.renderer, (Uint8)(rgb >> 16), (Uint8)(rgb >> 8), (Uint8)rgb, 255);
}

static const char *label(int s) {
    static const UiTextId names[LW_STAGES] = {
        [LW_START] = UI_LW_STAGE_START, [LW_GPU] = UI_LW_STAGE_GPU, [LW_FILES] = UI_LW_STAGE_FILES,
        [LW_MODS] = UI_LW_STAGE_MODS, [LW_MOD_MERGE] = UI_LW_STAGE_MOD_MERGE, [LW_SHADERS] = UI_LW_STAGE_SHADERS,
        [LW_PIPELINES] = UI_LW_STAGE_PIPELINES, [LW_GAME] = UI_LW_STAGE_GAME};
    return ui_text_in("en", names[s]);
}

static void line(int y, uint32_t rgb, const char *text) {
    char visible[41];
    snprintf(visible, sizeof visible, "%.40s", text);
    colour(rgb);
    SDL_RenderDebugText(panel.renderer, 16, (float)y, visible);
}

static void draw(const LwView *v, Uint64 now) {
    char text[256];
    const StartView *a = &v->at;
    const int elapsed = (int)v->elapsed_s, idle = (int)a->stall_for_s;
    colour(0x100d0a);
    SDL_RenderClear(panel.renderer);
    snprintf(text, sizeof text, "TOTK: Unbound  %s", rt_port_label);
    line(14, 0xdeb675, text);
    snprintf(text, sizeof text, "Elapsed %d:%02d", elapsed / 60, elapsed % 60);
    line(30, 0xa89f8e, text);
    if (v->failed) {
        line(51, 0xde8064, ui_text_in("en", UI_LW_FAILED));
        line(68, 0xf3ead8, v->why[0] ? v->why : "Open the log for details.");
    } else {
        if (a->total)
            snprintf(text, sizeof text, "%s (%llu/%llu)", label(a->stage),
                     (unsigned long long)a->done, (unsigned long long)a->total);
        else snprintf(text, sizeof text, "%s", label(a->stage));
        line(51, 0xf3ead8, text);
        if (a->op[0]) line(67, 0xcfc3ac, a->op);
        else if (a->other >= 0) line(67, 0xcfc3ac, label(a->other));
        colour(0x483a28);
        SDL_RenderFillRect(panel.renderer, &(SDL_FRect){16, 86, 320, 4});
        colour(0xbe985c);
        SDL_RenderFillRect(panel.renderer, &(SDL_FRect){16, 86, (float)(320 * a->share), 4});
        if (a->stalled) {
            snprintf(text, sizeof text, "%s - idle %d:%02d", label(a->stall_stage), idle / 60, idle % 60);
            line(101, 0xde8064, text);
        }
    }
    if (now < panel.until) line(116, 0xf3ead8, panel.result);
    colour(0x392d21);
    for (int i = 0; i < 2; i++) SDL_RenderFillRect(panel.renderer, &buttons[i]);
    colour(0xf3ead8);
    SDL_RenderDebugText(panel.renderer, 42, TOP + 8, ui_text_in("en", UI_LW_OPEN_LOG));
    SDL_RenderDebugText(panel.renderer, 178, TOP + 8, ui_text_in("en", UI_LW_SAVE_REPORT));
    SDL_RenderPresent(panel.renderer);
}

static void close_panel(int player) {
    SDL_DestroyRenderer(panel.renderer);
    SDL_DestroyWindow(panel.window);
    panel.window = NULL;
    lw_closed(player);
    plat_event_set(&panel.gone);
}

void lw_sdl_tick(void) {
    if (!panel.window) return;
    if (__atomic_load_n(&panel.leave, __ATOMIC_ACQUIRE)) {
        close_panel(0);
        return;
    }
    Uint64 now = SDL_GetTicks();
    if (now < panel.next) return;
    panel.next = now + 100;
    LwView v;
    lw_view(&v);
    if (v.failed && !panel.failed) {
        panel.failed = 1;
        SDL_RaiseWindow(panel.window);
    }
    draw(&v, now);
}

int lw_sdl_event(const SDL_Event *e) {
    if (!panel.id) return 0;
    if (e->type == SDL_EVENT_QUIT && panel.window) {
        close_panel(1);
        return 1;
    }
    // Discard late focus and resize events even after the loading window has gone.
    if (!(e->type >= SDL_EVENT_WINDOW_FIRST && e->type <= SDL_EVENT_WINDOW_LAST) &&
        e->type != SDL_EVENT_MOUSE_BUTTON_DOWN && e->type != SDL_EVENT_MOUSE_BUTTON_UP &&
        e->type != SDL_EVENT_MOUSE_MOTION && e->type != SDL_EVENT_MOUSE_WHEEL &&
        e->type != SDL_EVENT_KEY_DOWN && e->type != SDL_EVENT_KEY_UP) return 0;
    if (e->window.windowID != panel.id) return 0;
    if (!panel.window) return 1;
    if (e->type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) close_panel(1);
    else if (e->type == SDL_EVENT_MOUSE_BUTTON_DOWN && e->button.button == SDL_BUTTON_LEFT) {
        SDL_FPoint point = {e->button.x / ZOOM, e->button.y / ZOOM};
        for (int i = 0; i < 2; i++) {
            if (!SDL_PointInRectFloat(&point, &buttons[i])) continue;
            panel.result = i ? (lw_save_diagnostic() ? "Report saved" : "Could not save report")
                             : (lw_open_log() ? "Opening log" : "Log unavailable");
            panel.until = SDL_GetTicks() + 4000;
            panel.next = 0;
        }
    }
    return 1;
}

static void make_panel(void *result) {
    panel.thread = plat_thread_id();
    panel.window = SDL_CreateWindow("TOTK: Unbound", WIDTH * ZOOM, HEIGHT * ZOOM, SDL_WINDOW_HIDDEN);
    if (!panel.window) return;
    panel.id = SDL_GetWindowID(panel.window);
    panel.renderer = SDL_CreateRenderer(panel.window, "software");
    if (!panel.renderer) {
        SDL_DestroyWindow(panel.window);
        panel.window = NULL;
        return;
    }
    SDL_SetRenderScale(panel.renderer, ZOOM, ZOOM);
    lw_sdl_tick();
    SDL_ShowWindow(panel.window);
    *(int *)result = 1;
}

int lw_panel_open(int background) {
    if (background || !gfx_sdl_ready()) return 0;
    int opened = 0;
    plat_event_init(&panel.gone, 1, 0);
    gfx_window_sdl_run(make_panel, &opened);
    return opened;
}

// Called from open_window on the video thread. The present worker must never wait for that thread.
void lw_panel_raise(void) { if (panel.window) SDL_SetWindowAlwaysOnTop(panel.window, true); }
void lw_panel_leave(void) { __atomic_store_n(&panel.leave, 1, __ATOMIC_RELEASE); }
void lw_panel_fail(void) { /* The next tick reads the failure. */ }
void lw_panel_wait(void) { plat_event_wait(&panel.gone); }
int lw_panel_is_me(void) { return panel.thread == plat_thread_id(); }
int lw_console_leave(void) { return 0; }
int lw_console_make(void) { return 0; }
