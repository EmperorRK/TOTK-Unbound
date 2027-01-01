// The hand-over of gfx_window_sdl_main with the real SDL, AppKit, platform layer and Vulkan driver: the program on a second
// thread, the window on the first. Opens a small window that closes itself after a few seconds, without sound. macOS only,
// run by hand; tests/window_mac_test.py builds it and runs every way.
//
//   run      presents from a third thread while the window is sized, minimised, hidden, covered and shown again
//   quit     Cmd+W, which does nothing, then Cmd+Q while the end waits for a renderer that needs the first thread
//   early    Cmd+Q's message before there is a window
//   fail     the program ends itself before anything asked for video
//   return   the program returns while the window is open
#include <SDL3/SDL.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <vulkan/vulkan.h>

#include "../runtime/gfx_window_sdl.c"
#undef vkCmdPipelineBarrier       // vk_rec.h: the recorder's
#undef vkCmdClearColorImage
#undef vkBeginCommandBuffer
#undef vkEndCommandBuffer

#define CHECK(ok, ...) do { if (!(ok)) { printf("FAILED line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); fflush(stdout); _Exit(1); } } while (0)
#define VK(call) do { VkResult r_ = (call); CHECK(r_ == VK_SUCCESS, "%s: %d", #call, r_); } while (0)

// ---- the runtime around the window
static const char *how = "run", *size_set = "640x360";
static int stale = 1, closed, may_close;
const char *cfg_value(const char *n) { return !strcmp(n, "TOTK_WINDOW_SIZE") ? size_set : "0"; }
const char *cfg_get(const char *n) { (void)n; return NULL; }
int cfg_bool(const char *n) { (void)n; return 0; }
void cfg_set(const char *n, const char *v) { (void)n, (void)v; }
int cfg_save(void) { return 0; }
int gfx_cfg_fullscreen(void) { return 0; }
void gfx_cfg_window_size(int *w, int *h) { sscanf(size_set, "%dx%d", w, h); }
void gfx_window_mark_dirty(void) { __atomic_store_n(&stale, 1, __ATOMIC_SEQ_CST); }
void gfx_window_focus_changed(int in) { (void)in; }
void gfx_window_set_refresh(double hz) { (void)hz; }
void input_cursor_suspend(int on) { (void)on; }
void input_sdl_window(SDL_Window *w) { (void)w; }
void input_sdl_event(const SDL_Event *e) { (void)e; }
void input_sdl_idle(void) {}
void menu_sdl_event(const SDL_Event *e) { (void)e; }
int swkbd_sdl_event(const SDL_Event *e) { (void)e; return 0; }
int lw_sdl_event(const SDL_Event *e) { (void)e; return 0; }
void lw_sdl_tick(void) {}
void lw_game_window(void) {}
void rt_log(const char *f, ...) { va_list a; va_start(a, f), vprintf(f, a), va_end(a), printf("\n"); }
_Noreturn void rt_fatal(const char *f, ...) { va_list a; va_start(a, f), vprintf(f, a), va_end(a), printf("\n"), _Exit(70); }

// As the real one: saving waits for a lock of the renderer
static pthread_mutex_t renderer = PTHREAD_MUTEX_INITIALIZER;
void gfx_window_closed(void) {
    CHECK(may_close, "the window closes unasked");
    __atomic_store_n(&closed, 1, __ATOMIC_RELEASE);
    pthread_mutex_lock(&renderer);
    printf("closed on the %s thread\n", pthread_main_np() ? "first" : "second");
    plat_exit(0);
}

// ---- a renderer as small as they get, in swapchain.c's order
static struct {
    VkInstance inst; VkPhysicalDevice phys; VkDevice dev; VkQueue queue; VkSurfaceKHR surface; VkSwapchainKHR sc;
    VkImage image[8]; VkCommandPool pool; VkCommandBuffer cb; VkFence done; VkSemaphore ready, drawn[8];
    VkExtent2D size;
} v;
static struct { int frames, rebuilt, failed; double longest, build; const char *at; } seen_now;
static int leave;
static double ms(void) { return (double)plat_now_ns() / 1e6; }

static void device(void) {
    const char *ext[16];
    int n = gfx_window_vk_extensions(ext, 14);
    CHECK(n > 0, "no extensions");
    ext[n++] = "VK_KHR_portability_enumeration";
    VK(vkCreateInstance(&(VkInstanceCreateInfo){.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .flags = VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR,
        .pApplicationInfo = &(VkApplicationInfo){.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3},
        .enabledExtensionCount = (uint32_t)n, .ppEnabledExtensionNames = ext}, NULL, &v.inst));
    uint32_t one = 1;
    vkEnumeratePhysicalDevices(v.inst, &one, &v.phys);
    CHECK(one && v.phys, "no GPU");
    VkPhysicalDeviceProperties p;
    vkGetPhysicalDeviceProperties(v.phys, &p);
    printf("GPU %s, driver %#x\n", p.deviceName, p.driverVersion);
    const char *const swap[] = {"VK_KHR_swapchain"};
    const float prio = 1;
    VK(vkCreateDevice(v.phys, &(VkDeviceCreateInfo){.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1,
        .pQueueCreateInfos = &(VkDeviceQueueCreateInfo){.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &prio},
        .enabledExtensionCount = 1, .ppEnabledExtensionNames = swap}, NULL, &v.dev));
    vkGetDeviceQueue(v.dev, 0, 0, &v.queue);
    VK(vkCreateCommandPool(v.dev, &(VkCommandPoolCreateInfo){.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT}, NULL, &v.pool));
    VK(vkAllocateCommandBuffers(v.dev, &(VkCommandBufferAllocateInfo){.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = v.pool, .commandBufferCount = 1}, &v.cb));
    VK(vkCreateFence(v.dev, &(VkFenceCreateInfo){.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .flags = VK_FENCE_CREATE_SIGNALED_BIT}, NULL, &v.done));
    const VkSemaphoreCreateInfo s = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VK(vkCreateSemaphore(v.dev, &s, NULL, &v.ready));
    for (int i = 0; i < 8; i++) VK(vkCreateSemaphore(v.dev, &s, NULL, &v.drawn[i]));
}

static int build(void) {
    VkSurfaceCapabilitiesKHR can;
    const double from = ms();
    __atomic_store_n(&stale, 0, __ATOMIC_SEQ_CST);
    VK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(v.phys, v.surface, &can));
    int w, h;
    wsys_client_size(&w, &h);
    if (!can.currentExtent.width || !can.currentExtent.height) return 0;
    v.size = can.currentExtent;
    if (v.size.width == UINT32_MAX) v.size = (VkExtent2D){(uint32_t)w, (uint32_t)h};
    uint32_t images = can.minImageCount + 1;      // as swapchain.c
    if (can.maxImageCount && images > can.maxImageCount) images = can.maxImageCount;
    static int said;
    if (!said++) printf("surface: %u to %u images, currentExtent %ux%u, window %dx%d\n", can.minImageCount, can.maxImageCount, v.size.width, v.size.height, w, h);
    CHECK((int)v.size.width == w && (int)v.size.height == h || __atomic_load_n(&stale, __ATOMIC_SEQ_CST), "the surface has %ux%u, the window %dx%d", v.size.width, v.size.height, w, h);
    vkDeviceWaitIdle(v.dev);
    VkSwapchainKHR old = v.sc;
    VK(vkCreateSwapchainKHR(v.dev, &(VkSwapchainCreateInfoKHR){.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR, .surface = v.surface, .minImageCount = images,
        .imageFormat = VK_FORMAT_B8G8R8A8_UNORM, .imageExtent = v.size, .imageArrayLayers = 1, .imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT, .preTransform = can.currentTransform,
        .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, .presentMode = VK_PRESENT_MODE_FIFO_KHR, .clipped = 1, .oldSwapchain = old}, NULL, &v.sc));
    if (old) vkDestroySwapchainKHR(v.dev, old, NULL);
    uint32_t n = 8;
    VK(vkGetSwapchainImagesKHR(v.dev, v.sc, &n, v.image));
    seen_now.rebuilt++;
    if (ms() - from > seen_now.build) seen_now.build = ms() - from;
    return 1;
}

static void took(double from, const char *at) { if (ms() - from > seen_now.longest) seen_now.longest = ms() - from, seen_now.at = at; }

static void frame(void) {
    uint32_t i;
    if (wsys_minimized() || ((!v.sc || __atomic_load_n(&stale, __ATOMIC_SEQ_CST)) && !build())) { plat_sleep_ms(16); return; }
    VK(vkWaitForFences(v.dev, 1, &v.done, 1, UINT64_MAX));
    double t = ms();
    VkResult r = vkAcquireNextImageKHR(v.dev, v.sc, 1000000000ull, v.ready, NULL, &i);
    took(t, "acquire");
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) stale = 1;
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) { seen_now.failed++; return; }
    vkResetFences(v.dev, 1, &v.done);
    vkBeginCommandBuffer(v.cb, &(VkCommandBufferBeginInfo){.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO});
    VkImageMemoryBarrier b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                              .image = v.image[i], .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    vkCmdPipelineBarrier(v.cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
    vkCmdClearColorImage(v.cb, v.image[i], b.newLayout, &(VkClearColorValue){.float32 = {0.05f, 0.2f, 0.25f, 1}}, 1, &b.subresourceRange);
    b.oldLayout = b.newLayout, b.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, b.srcAccessMask = b.dstAccessMask, b.dstAccessMask = 0;
    vkCmdPipelineBarrier(v.cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, NULL, 0, NULL, 1, &b);
    vkEndCommandBuffer(v.cb);
    VK(vkQueueSubmit(v.queue, 1, &(VkSubmitInfo){.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .waitSemaphoreCount = 1, .pWaitSemaphores = &v.ready,
        .pWaitDstStageMask = &(VkPipelineStageFlags){VK_PIPELINE_STAGE_TRANSFER_BIT}, .commandBufferCount = 1, .pCommandBuffers = &v.cb, .signalSemaphoreCount = 1,
        .pSignalSemaphores = &v.drawn[i]}, v.done));
    t = ms();
    r = vkQueuePresentKHR(v.queue, &(VkPresentInfoKHR){.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .waitSemaphoreCount = 1, .pWaitSemaphores = &v.drawn[i],
        .swapchainCount = 1, .pSwapchains = &v.sc, .pImageIndices = &i});
    took(t, "present");
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) stale = 1;
    seen_now.frames++;
}

static int anew;                             // the renderer starts its counts again
static void render(void *u) {
    (void)u;
    while (!__atomic_load_n(&leave, __ATOMIC_ACQUIRE)) {
        if (__atomic_exchange_n(&anew, 0, __ATOMIC_ACQ_REL)) memset(&seen_now, 0, sizeof seen_now), seen_now.at = "-";
        frame();
    }
}

// ---- what happens to the window
static void step(const char *what, int time) {
    printf("%-16s ", what), fflush(stdout);
    plat_sleep_ms((uint32_t)time);
    int w, h;
    wsys_client_size(&w, &h);
    printf("%4d frames in %d ms, %d not drawn, %d swapchains (%.0f ms), longest wait %.0f ms (%s); window %dx%d density %.2f unseen %d\n", seen_now.frames, time,
           seen_now.failed, seen_now.rebuilt, seen_now.build, seen_now.longest, seen_now.at, w, h, gfx_window_sdl_density(), wsys_minimized());
    fflush(stdout);
    __atomic_store_n(&anew, 1, __ATOMIC_RELEASE);   // so what follows counts from here on, the change itself too
}
static void stall(void *u) { (void)u; plat_sleep_ms(1500); }   // the first thread is busy: who waits for it?
static SDL_Window *cover;
static void minimise(void *u) { (void)u; SDL_MinimizeWindow(window); }
static void restore(void *u) { (void)u; SDL_RestoreWindow(window); }
static void hide(void *u) { (void)u; SDL_HideWindow(window); }
static void show(void *u) { (void)u; SDL_ShowWindow(window); }
static id app(void) { return ((id (*)(Class, SEL))objc_msgSend)(objc_getClass("NSApplication"), sel_registerName("sharedApplication")); }
static void tell_app(void *name) { ((void (*)(id, SEL, id))objc_msgSend)(app(), sel_registerName(name), NULL); }
static void put_cover(void *u) {
    int x, y, w, h;
    (void)u;
    SDL_GetWindowPosition(window, &x, &y), SDL_GetWindowSize(window, &w, &h);
    cover = SDL_CreateWindow("cover", w + 40, h + 80, SDL_WINDOW_ALWAYS_ON_TOP);
    SDL_SetWindowPosition(cover, x - 20, y - 50), SDL_SyncWindow(cover);
    SDL_Surface *s = SDL_GetWindowSurface(cover);
    SDL_FillSurfaceRect(s, NULL, 0x402010), SDL_UpdateWindowSurface(cover);
}
// What the menu does for Cmd+W. The menu itself and the real key want the focus, so SDL is told of Cmd here.
static void cmd_w(void *u) {
    (void)u;
    SDL_SetModState(SDL_KMOD_LGUI);
    const id w = SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, NULL);
    ((void (*)(id, SEL, id))objc_msgSend)(w, sel_registerName("performClose:"), NULL);
}
static void let_go(void *u) { (void)u; SDL_SetModState(SDL_KMOD_NONE); }
static void nothing(void *u) { (void)u; }
static void take_cover(void *u) { (void)u; SDL_DestroyWindow(cover); }

static void open_all(void) {
    device();
    CHECK(wsys_open(), "no window");
    v.surface = wsys_surface(v.inst);
    CHECK(v.surface, "no surface");
}

static int close_requests;
static bool SDLCALL watch(void *u, SDL_Event *e) { (void)u; close_requests += e->type == SDL_EVENT_WINDOW_CLOSE_REQUESTED; return true; }

static int program_run(int argc, char **argv) {
    (void)argc, (void)argv;
    CHECK(!pthread_main_np(), "the program has the first thread");
    if (!strcmp(how, "fail")) return 3;
    if (!strcmp(how, "early")) {
        CHECK(video_works(), "no video");
        gfx_window_sdl_run(tell_app, "terminate:");
        plat_sleep_ms(1500);
        printf("still there\n");
        return 4;
    }
    open_all();
    plat_thread_spawn(render, NULL, "render", 0);
    SDL_AddEventWatch(watch, NULL);
    step("open", 700);
    if (!strcmp(how, "return")) return 5;
    if (!strcmp(how, "quit")) {
        on_window(cmd_w, NULL), step("Cmd+W", 500);
        on_window(let_go, NULL);
        CHECK(!closed && close_requests == 1, "Cmd+W closes the game");
        may_close = 1;
        pthread_mutex_lock(&renderer);
        push(video.task, &(Task){.fn = tell_app, .arg = "terminate:"});   // and for Cmd+Q
        while (!__atomic_load_n(&closed, __ATOMIC_ACQUIRE)) plat_sleep_ms(1);
        plat_sleep_ms(50);
        on_window(nothing, NULL);   // as a folder dialog opened from the menu, which the renderer draws
        pthread_mutex_unlock(&renderer);
        plat_sleep_ms(3000);
        return 6;
    }
    wsys_resize(800, 450), step("800x450 pixels", 700);
    push(video.task, &(Task){.fn = stall}), plat_sleep_ms(100), gfx_window_mark_dirty(), step("first thread busy", 1000), plat_sleep_ms(600);
    on_window(minimise, NULL), step("minimised", 2000);
    on_window(restore, NULL), step("restored", 1000);
    on_window(hide, NULL), step("window hidden", 1000);
    on_window(show, NULL), step("window shown", 700);
    on_window(tell_app, "hide:"), step("Cmd+H", 2000);
    on_window(tell_app, "unhide:"), step("back", 1000);
    on_window(put_cover, NULL), step("covered", 2500);
    on_window(take_cover, NULL), step("uncovered", 700);
    leave = 1;
    plat_sleep_ms(50);
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 1) how = argv[1];
    alarm(25);                    // a deadlock ends, too
    return gfx_window_sdl_main(program_run, argc, argv);
}
