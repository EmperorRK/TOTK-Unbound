// See vk_fg.h. AMD's frame interpolation and its optical flow, from the FidelityFX SDK 1.1.4, called one by one. The SDK
// would rather own the swapchain, which it can only on Windows, and which would go around the port's present. NVIDIA's is
// one call to the driver's NGX (ngx.c), which takes the same pictures.
//
// Both work on the bytes of the window's texture, or on an HDR display on the game's float picture: AMD's code on the
// picture itself, NVIDIA's on the display's codes for it (fg_pq.c).
#include "vk_fg.h"

#include <stdlib.h>
#include <string.h>

#include <FidelityFX/host/ffx_frameinterpolation.h>
#include <FidelityFX/host/ffx_opticalflow.h>

#include "ffx_host.h"
#include "fg_pictures.h"
#include "fg_pq.h"
extern "C" {
#include "cfg.h"
#include "fg_times.h"
#include "host.h"
#include "ngx.h"
#include "resolution.h"
#include "upscaler.h"
#include "vk_cfx.h"
#include "vk_rec.h"
}

// ---- the setting
typedef struct { const char *name; VkFgEngine engine; int each; } Choice;   // each: pictures shown for one of the game's
static const Choice choices[] = {{"off", VK_FG_OFF, 1}, {"fsr3", VK_FG_FSR3, 2}, {"dlss", VK_FG_DLSS, 2}, {"dlss_3x", VK_FG_DLSS, 3}, {"dlss_4x", VK_FG_DLSS, 4}, {nullptr, VK_FG_OFF, 1}};
enum { CHOICES = sizeof choices / sizeof *choices - 1 };   // the last is for a word that is none of them

static const Choice &chosen(void) {
    static uint64_t known;       // the settings' version and the index, in one so that a reader has both of one time
    const uint64_t version = (uint64_t)cfg_version() + 1;
    uint64_t k = __atomic_load_n(&known, __ATOMIC_RELAXED);
    if (k >> 3 != version) {
        const char *v = cfg_value("TOTK_FRAME_GEN");
        unsigned i = 0;
        while (i < CHOICES && strcmp(v, choices[i].name)) i++;
        if ((k & 7) != i) rt_log("fg: frame_gen = %s%s", v, i < CHOICES ? "" : ", which nothing here answers to: off");
        k = version << 3 | i;
        __atomic_store_n(&known, k, __ATOMIC_RELAXED);
    }
    return choices[k & 7];
}

extern "C" VkFgEngine vk_fg_engine(void) { return chosen().engine; }

extern "C" int vk_fg_wants_dlss(void) {
    static int at_start = -1;
    if (at_start < 0) at_start = vk_fg_engine() == VK_FG_DLSS;
    return at_start;
}

extern "C" int vk_fg_mult(void) {
    const Choice &c = chosen();
    const int most = c.engine == VK_FG_DLSS ? ngx_dlssg_max_mult() : c.each;
    return c.each < most ? c.each : most;
}

extern "C" int vk_fg_dlss_most(void) { return ngx_dlssg_max_mult(); }

extern "C" int vk_fg_dlss_missing(void) {
    if (!res_dlssg_dll()) return UPSCALER_MISSING_DLL;
    const bool there = vk_fg_wants_dlss() && ngx_asked() ? ngx_dlssg_available() : vk_ctx()->props.vendorID == 0x10de;
    return there ? 0 : UPSCALER_MISSING_GPU;
}

// ---- AMD's part
// Made for a picture and for scenes up to a size. The game's dynamic resolution moves the scene between sizes all the
// time, and each frame may have its own.
typedef struct {
    uint32_t w, h, most_w, most_h;
    VkFormat format;             // of the window's texture, by its bytes; or of the HDR picture AMD's code gets
    int inverted, infinite;
} Made;

// Images that go from step to step, and two of each that go from frame to frame
enum { FLOW, FLOW_CUTS, DEPTH, MOTION = DEPTH + 2, DEPTH_BEFORE = MOTION + 2 };

static struct {
    int failed;                  // for this run
    Made is;                     // w 0: nothing is
    FfxHost own, effects;        // for the images between the two effects, and for the effects
    FfxHostImages between;
    FfxOpticalflowContext flow;
    FfxFrameInterpolationContext frames;
    bool has_flow, has_frames;
    FfxHostTurns turns;
} amd;

static struct {
    VkFormat window;             // the window texture's format as last seen
    int past;                    // the last frame has one before it, so its depth and picture are there
    int side;                    // of the pairs in amd.between
    uint32_t w, h;               // the scene
    uint64_t at;                 // when it was prepared
    uint64_t id;
    float luminance;             // the last HDR picture's largest, in AMD's nits
    float vp[16];                // its view-projection
    // this frame
    int prepared, reset;
    VkFgEngine engine;
    VkFgScene scene;
    float vp_before[16];         // the last frame's
    float ms;
    int has_picture, hdr;
    FgPictures picture;
    VkFormat hdr_format;
    VkImage made_for;            // the window's texture whose frame has one in between
} now = {.window = VK_FORMAT_R8G8B8A8_UNORM};

static struct { FgPictures of; VkImage made_for, before; } shown;   // the last frame's, for the present
static struct { uint64_t made, afresh, resized, without, logged; } count;
static int menu_open;

static bool says(FfxErrorCode e, const char *what) {
    if (e != FFX_OK) rt_log("fg: AMD's %s failed (%#x): no frame generation until the next start", what, (unsigned)e);
    return e != FFX_OK;
}

static void take_down(void) {    // the device is idle
    ffx_host_images_close(&amd.between);
    if (amd.has_frames) ffxFrameInterpolationContextDestroy(&amd.frames);
    if (amd.has_flow) ffxOpticalflowContextDestroy(&amd.flow);
    ffx_host_close(&amd.effects), ffx_host_close(&amd.own);
    amd.has_flow = amd.has_frames = false, amd.is = {};
    now.past = 0;
}

static bool set_up(const Made &m) {
    if (says(ffx_host_open(&amd.own, 1), "backend") || says(ffx_host_open(&amd.effects, 2), "backend")) return false;

    FfxOpticalflowContextDescription flow = {};
    flow.backendInterface = amd.effects.sdk, flow.resolution = {m.w, m.h};
    if (says(ffxOpticalflowContextCreate(&amd.flow, &flow), "optical flow")) return false;
    amd.has_flow = true;

    FfxFrameInterpolationContextDescription frames = {};
    frames.backendInterface = amd.effects.sdk, frames.displaySize = {m.w, m.h}, frames.maxRenderSize = {m.most_w, m.most_h};
    if (m.inverted) frames.flags |= FFX_FRAMEINTERPOLATION_ENABLE_DEPTH_INVERTED;
    if (m.infinite) frames.flags |= FFX_FRAMEINTERPOLATION_ENABLE_DEPTH_INFINITE;
    const bool bytes = m.format == VK_FORMAT_R8G8B8A8_UNORM || m.format == VK_FORMAT_B8G8R8A8_UNORM;
    frames.backBufferFormat = ffxGetSurfaceFormatVK(m.format);
    frames.previousInterpolationSourceFormat = ffxGetSurfaceFormatVK(bytes ? VK_FORMAT_R8G8B8A8_UNORM : m.format);   // FgPictures.before_format: it is copied
    if (says(ffxFrameInterpolationContextCreate(&amd.frames, &frames), "frame interpolation")) return false;
    amd.has_frames = true;

    FfxOpticalflowSharedResourceDescriptions f = {};
    FfxFrameInterpolationSharedResourceDescriptions i = {};
    if (says(ffxOpticalflowGetSharedResourceDescriptions(&amd.flow, &f), "optical flow") ||
        says(ffxFrameInterpolationGetSharedResourceDescriptions(&amd.frames, &i), "frame interpolation") ||
        says(ffx_host_images_open(&amd.between, &amd.own, FFX_EFFECT_SHAREDAPIBACKEND), "backend"))
        return false;
    const FfxCreateResourceDescription *const in_order[] = {&f.opticalFlowVector, &f.opticalFlowSCD, &i.dilatedDepth, &i.dilatedDepth,
                                                            &i.dilatedMotionVectors, &i.dilatedMotionVectors,
                                                            &i.reconstructedPrevNearestDepth, &i.reconstructedPrevNearestDepth};
    for (const auto *image : in_order)
        if (says(ffx_host_images_add(&amd.between, image), "backend")) return false;
    amd.is = m;
    return true;
}

static bool fits(const Made &m) {
    return amd.is.w == m.w && amd.is.h == m.h && m.most_w <= amd.is.most_w && m.most_h <= amd.is.most_h && amd.is.format == m.format &&
           amd.is.inverted == m.inverted && amd.is.infinite == m.infinite;
}
static uint32_t larger(uint32_t a, uint32_t b) { return a > b ? a : b; }

static bool room_for(const VkFgScene *s) {
    Made m = {s->ow, s->oh, larger(s->w, s->ow), larger(s->h, s->oh), now.window, s->inverted, s->infinite};
    if (fits(m)) return true;
    if (amd.is.w) {              // the GPU may be at work on frames with the old one
        if (amd.is.w == m.w && amd.is.h == m.h) m.most_w = larger(m.most_w, amd.is.most_w), m.most_h = larger(m.most_h, amd.is.most_h);
        vk_queue_lock();
        vkDeviceWaitIdle(vk_ctx()->device);
        vk_queue_unlock();
        take_down();
    }
    if (!set_up(m)) return take_down(), false;
    rt_log("fg: AMD's frame generation is ready for %ux%u, scenes up to %ux%u, window texture format %d", m.w, m.h, m.most_w, m.most_h, (int)m.format);
    return true;
}

// ---- when
static int dlss_failed;          // for this run
static int failed(VkFgEngine e) { return e == VK_FG_OFF || __atomic_load_n(e == VK_FG_DLSS ? &dlss_failed : &amd.failed, __ATOMIC_RELAXED); }
static int fail(void) { return __atomic_store_n(now.engine == VK_FG_DLSS ? &dlss_failed : &amd.failed, 1, __ATOMIC_RELAXED), 0; }

extern "C" int vk_fg_active(void) {
    const VkFgEngine e = vk_fg_engine();
    if (e == VK_FG_DLSS && !ngx_dlssg_available()) {
        static int told;
        if (!told)
            told = 1, rt_log("fg: no DLSS frame generation: %s", vk_fg_wants_dlss() ? "this PC cannot run it (see the ngx: lines)" : "it begins with the next start");
        return 0;
    }
    return !failed(e);
}
extern "C" void vk_fg_menu(int open) { __atomic_store_n(&menu_open, open, __ATOMIC_RELAXED); }
extern "C" int vk_fg_wanted(void) { return vk_fg_active() && !__atomic_load_n(&menu_open, __ATOMIC_RELAXED); }

// ---- the end of the scene
extern "C" int vk_fg_prepare(VkCommandBuffer cb, const VkFgScene *s) {
    const VkFgEngine engine = vk_fg_engine();
    if (!vk_fg_active()) return 0;
    if (engine != now.engine) now.engine = engine, now.past = 0;   // the other one has seen no frame yet
    const uint64_t t = kern_now_ns(), took = now.at ? t - now.at : 0;
    now.at = t, now.ms = took && took < 100000000 ? (float)(took / 1e6) : 16.67f;   // after a pause as at 60 fps
    const bool resized = s->w != now.w || s->h != now.h;   // what is kept of the last frame has its size
    now.w = s->w, now.h = s->h, now.scene = *s;
    memcpy(now.vp_before, now.vp, sizeof now.vp), memcpy(now.vp, s->vp, sizeof now.vp);
    if (engine == VK_FG_DLSS) {
        if (resized && now.past) count.resized++;
        now.reset = s->reset || resized || !now.past;
        return now.prepared = 1;
    }
    if (!room_for(s)) return fail();
    now.side ^= 1;

    FfxFrameInterpolationPrepareDescription d = {};
    d.commandList = ffxGetCommandListVK(cb), d.frameID = ++now.id, d.frameTimeDelta = now.ms;
    d.renderSize = {s->w, s->h}, d.jitterOffset = {s->jx, s->jy}, d.motionVectorScale = {1, 1};   // both in pixels of the scene
    d.depth = ffx_host_image(s->depth, VK_FORMAT_D32_SFLOAT, s->w, s->h, FFX_HOST_READS);
    d.motionVectors = ffx_host_image(s->mv, VK_FORMAT_R16G16_SFLOAT, s->w, s->h, FFX_HOST_READS);
    d.dilatedDepth = ffx_host_images_get(&amd.between, DEPTH + now.side);
    d.dilatedMotionVectors = ffx_host_images_get(&amd.between, MOTION + now.side);
    d.reconstructedPrevDepth = ffx_host_images_get(&amd.between, DEPTH_BEFORE + now.side);
    d.cameraNear = s->near_m, d.cameraFar = s->far_m, d.cameraFovAngleVertical = s->fov_y, d.viewSpaceToMetersFactor = 1;
    memcpy(d.cameraPosition, s->pos, sizeof s->pos), memcpy(d.cameraForward, s->fwd, sizeof s->fwd);
    memcpy(d.cameraUp, s->up, sizeof s->up), memcpy(d.cameraRight, s->right, sizeof s->right);
    vk_fg_mark(cb, FG_T_PREP0);
    rec_drain();                 // AMD's code records into cb by itself
    const FfxErrorCode e = ffxFrameInterpolationPrepare(&amd.frames, &d);
    vk_fg_mark(cb, FG_T_PREP1);
    if (says(e, "preparation")) return fail();
    if (resized && now.past) count.resized++;
    now.reset = s->reset || resized || !now.past;
    return now.prepared = 1;
}

// ---- before the HUD
extern "C" int vk_fg_hudless(VkCommandBuffer cb, VkImage src, VkFormat fmt, uint32_t level, uint32_t layer, uint32_t w, uint32_t h, int hdr) {
    if (!now.prepared || failed(now.engine)) return 0;
    vk_fg_mark(cb, FG_T_HL0);
    if (!fg_pictures_take(cb, src, fmt, level, layer, w, h, hdr, vk_fg_mult() - 1, &now.picture)) return fail();
    vk_fg_mark(cb, FG_T_HL1);
    now.hdr = hdr, now.hdr_format = fmt;
    return now.has_picture = 1;
}

// ---- the finished picture
static VkFormat bytes_of(VkFormat f) {   // an sRGB image is read as the numbers in it
    return f == VK_FORMAT_R8G8B8A8_SRGB ? VK_FORMAT_R8G8B8A8_UNORM : f == VK_FORMAT_B8G8R8A8_SRGB ? VK_FORMAT_B8G8R8A8_UNORM : f;
}

static bool window_fits(VkFormat fmt, uint32_t w, uint32_t h) {
    const VkFormat f = now.hdr ? now.picture.before_format : bytes_of(fmt);
    const bool known = now.hdr ? fmt == now.hdr_format : f == VK_FORMAT_R8G8B8A8_UNORM || f == VK_FORMAT_B8G8R8A8_UNORM;
    if (known && f == amd.is.format && w == amd.is.w && h == amd.is.h && w == now.picture.w && h == now.picture.h) return true;
    static int told;
    if (told++ < 4)
        rt_log("fg: no frame in between: the window's texture is %ux%u of format %d, it was expected as %ux%u of format %d, and the picture before the HUD is %ux%u",
               w, h, (int)fmt, amd.is.w, amd.is.h, (int)amd.is.format, now.picture.w, now.picture.h);
    if (known) now.window = f;   // for the next frame
    return false;
}

// AMD's code wants the brightness that is to count as 1, in units of 1/80 of white. The tonemap ends at the display's peak (vk_hdr_support:
// peak over the HUD's white, times that white), but what follows it may go a little over.
static float hdr_top(void) {
    float s[4];
    vk_hdr_support(s);
    return 80 * s[0] * s[1] * 1.25f;
}

static FfxErrorCode make(VkCommandBuffer cb, VkImage finished, float top) {
    static int debug = -1;       // TOTK_FG_DEBUG=1: AMD's picture of its inputs
    if (debug < 0) debug = rt_knob("FG_DEBUG", "0");
    const FgPictures &p = now.picture;
    const FfxResource before = ffx_host_image(p.before_hud, p.before_format, p.w, p.h, FFX_HOST_READS);
    const FfxBackbufferTransferFunction coded = now.hdr ? FFX_BACKBUFFER_TRANSFER_FUNCTION_SCRGB : FFX_BACKBUFFER_TRANSFER_FUNCTION_SRGB;

    FfxOpticalflowDispatchDescription f = {};
    f.commandList = ffxGetCommandListVK(cb), f.color = before, f.reset = now.reset, f.backbufferTransferFunction = coded;
    if (now.hdr) f.minMaxLuminance = {0, top};
    f.opticalFlowVector = ffx_host_images_get(&amd.between, FLOW), f.opticalFlowSCD = ffx_host_images_get(&amd.between, FLOW_CUTS);
    const FfxErrorCode e = ffxOpticalflowContextDispatch(&amd.flow, &f);
    if (e != FFX_OK) return e;

    FfxFrameInterpolationDispatchDescription d = {};
    d.commandList = f.commandList, d.frameID = now.id, d.frameTimeDelta = now.ms, d.reset = now.reset;
    if (debug) d.flags = FFX_FRAMEINTERPOLATION_DISPATCH_DRAW_DEBUG_VIEW;
    d.displaySize = {p.w, p.h}, d.renderSize = {now.w, now.h}, d.interpolationRect = {0, 0, (int)p.w, (int)p.h};
    d.currentBackBuffer = ffx_host_image(finished, amd.is.format, p.w, p.h, FFX_HOST_READS), d.currentBackBuffer_HUDLess = before;
    d.output = ffx_host_image(p.made[0], p.made_format, p.w, p.h, FFX_HOST_WRITES);
    d.backBufferTransferFunction = coded, d.minMaxLuminance[1] = top;
    d.opticalFlowVector = f.opticalFlowVector, d.opticalFlowSceneChangeDetection = f.opticalFlowSCD;
    d.opticalFlowBlockSize = 8, d.opticalFlowBufferSize = {p.w / 8, p.h / 8}, d.opticalFlowScale = {1.0f / p.w, 1.0f / p.h};
    d.dilatedDepth = ffx_host_images_get(&amd.between, DEPTH + now.side);
    d.dilatedMotionVectors = ffx_host_images_get(&amd.between, MOTION + now.side);
    d.reconstructedPrevDepth = ffx_host_images_get(&amd.between, DEPTH_BEFORE + now.side);
    d.cameraNear = now.scene.near_m, d.cameraFar = now.scene.far_m, d.cameraFovAngleVertical = now.scene.fov_y, d.viewSpaceToMetersFactor = 1;
    return ffxFrameInterpolationDispatch(&amd.frames, &d);
}

static int made_one(VkCommandBuffer cb, uint64_t fence, uint64_t frame, VkImage win, VkFormat fmt, const char *by) {
    const FgPictures &p = now.picture;
    if (!count.made)
        rt_log("fg: the first %s in between by %s (%s): %ux%u, from a scene of %ux%u", p.count > 1 ? "frames" : "frame", by, now.hdr ? "HDR" : "SDR", p.w, p.h, now.w, now.h);
    count.made++, count.afresh += now.reset;
    fg_pictures_shoot(cb, fence, frame, &p, win, fmt);
    now.made_for = win;
    return 1;
}

// ---- NVIDIA's part
static int dlss_generate(VkCommandBuffer cb, uint64_t fence, uint64_t frame, VkImage win, VkFormat fmt, uint32_t w, uint32_t h) {
    const FgPictures &p = now.picture;
    // Without HDR the finished picture has to have the format of the one before the HUD
    if (w != p.w || h != p.h || (now.hdr ? fmt != now.hdr_format : bytes_of(fmt) != p.before_format)) {
        static int told;
        if (told++ < 4)
            rt_log("fg: no frame in between: the window's texture is %ux%u of format %d, the picture before the HUD %ux%u of format %d", w, h, (int)fmt, p.w, p.h, (int)p.before_format);
        return 0;
    }
    VkImageView finished_view = VK_NULL_HANDLE;
    const VkImage finished = now.hdr ? fg_pictures_finished(cb, &p, win, fmt, &finished_view) : win;
    VkImageView own_view = VK_NULL_HANDLE;
    if (!finished_view) {
        VkImageViewCreateInfo vi = {};
        vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, vi.image = finished, vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = p.before_format, vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        if (vkCreateImageView(vk_ctx()->device, &vi, NULL, &own_view) != VK_SUCCESS) return fail();
        finished_view = own_view;
        vk_defer_view(own_view);     // the window's texture may be another one next frame
    }

    NgxDlssgFrame f = {};
    f.count = p.count, f.w = w, f.h = h, f.rw = now.w, f.rh = now.h;
    f.color = {finished, finished_view, p.before_format}, f.hudless = {p.before_hud, p.before_view, p.before_format};
    for (int k = 0; k < f.count; k++) f.out[k] = {p.made[k], p.made_view[k], p.made_format};
    if (now.hdr) {
        FgPq pq;
        if (!fg_pq_encode(cb, finished_view, p.before_view, w, h, f.count, &pq)) return fail();
        f.color = {pq.finished.image, pq.finished.view, FG_PQ_FORMAT}, f.hudless = {pq.before_hud.image, pq.before_hud.view, FG_PQ_FORMAT};
        for (int k = 0; k < f.count; k++) f.out[k] = {pq.made[k].image, pq.made[k].view, FG_PQ_FORMAT};
    }
    const VkFgScene &s = now.scene;
    f.depth = {s.depth, s.depth_view, VK_FORMAT_D32_SFLOAT}, f.motion = {s.mv, s.mv_view, VK_FORMAT_R16G16_SFLOAT};
    f.hdr = now.hdr, f.reset = now.reset, f.inverted = s.inverted;
    memcpy(f.vp, s.vp, sizeof f.vp), memcpy(f.prev_vp, now.vp_before, sizeof f.prev_vp), memcpy(f.proj, s.proj, sizeof f.proj);
    memcpy(f.cam_pos, s.pos, sizeof f.cam_pos), memcpy(f.cam_up, s.up, sizeof f.cam_up);
    memcpy(f.cam_right, s.right, sizeof f.cam_right), memcpy(f.cam_fwd, s.fwd, sizeof f.cam_fwd);
    f.near_m = s.near_m, f.far_m = s.far_m, f.fov_y = s.fov_y;
    vk_fg_mark(cb, FG_T_FI0);
    vk_cfx_barrier(cb);
    rec_drain();                 // NVIDIA's code records into cb by itself
    const int ok = ngx_dlssg_dispatch(cb, &f);
    vk_cfx_barrier(cb);
    if (ok > 0 && now.hdr) fg_pq_decode(cb, p.made_view, f.count);
    vk_fg_mark(cb, FG_T_FI1);
    return ok > 0 ? made_one(cb, fence, frame, win, fmt, "DLSS") : ok ? fail() : 0;
}

extern "C" int vk_fg_generate(VkCommandBuffer cb, uint64_t fence, uint64_t frame, VkImage win, VkFormat fmt, uint32_t w, uint32_t h) {
    if (!now.has_picture || failed(now.engine)) return 0;
    if (now.engine == VK_FG_DLSS) return dlss_generate(cb, fence, frame, win, fmt, w, h);
    if (!window_fits(fmt, w, h)) return 0;
    if (!ffx_host_turn(&amd.turns, fence, "fg")) return fail();
    float top = 1;
    VkImage finished = win;
    if (now.hdr) {
        top = hdr_top();
        if (top != now.luminance) now.luminance = top, now.reset = 1;   // the last frame's numbers mean another light
        finished = fg_pictures_finished(cb, &now.picture, win, fmt, NULL);
    }
    vk_fg_mark(cb, FG_T_FI0);
    rec_drain();
    const FfxErrorCode e = make(cb, finished, top);
    vk_cfx_barrier(cb);
    vk_fg_mark(cb, FG_T_FI1);
    if (says(e, "frame interpolation")) return fail();
    return made_one(cb, fence, frame, win, fmt, "FSR 3");
}

// ---- between frames
static void log_counts(int whole) {
    rt_log("fg: %llu frames in between made, %llu of them without a past (%llu for another scene size); %llu frames got none", (unsigned long long)count.made,
           (unsigned long long)count.afresh, (unsigned long long)count.resized, (unsigned long long)count.without);
    fg_times_log(whole);
}

extern "C" void vk_fg_frame(void) {
    const bool made = now.made_for != VK_NULL_HANDLE;
    if (now.prepared && !made) count.without++;
    fg_times_frame();
    shown = {};
    if (now.has_picture) shown.of = now.picture, shown.before = now.picture.before_hud, shown.made_for = now.made_for, fg_pictures_turn();
    now.past = made;
    now.prepared = now.has_picture = 0, now.made_for = VK_NULL_HANDLE;
    if (count.made >= count.logged + 600) count.logged = count.made, log_counts(0);
}

static int test(void) {
    static int t = -1;
    if (t < 0) t = rt_knob("FG_TEST", "0");
    return t;
}

extern "C" int vk_fg_present_gens(VkImage presented, VkImage out[3], VkFormat *fmt) {
    if (test() || !shown.made_for || presented != shown.made_for) return 0;
    for (int k = 0; k < shown.of.count; k++) out[k] = shown.of.made[k];
    *fmt = shown.of.made_format;
    return shown.of.count;
}

extern "C" int vk_fg_present_swap(VkImage *img, VkFormat *fmt) {
    const VkImage i = test() == 1 && shown.made_for ? shown.of.made[0] : test() == 2 ? shown.before : VK_NULL_HANDLE;
    if (!i) return 0;
    *img = i, *fmt = test() == 1 ? shown.of.made_format : shown.of.before_format;
    return 1;
}

extern "C" void vk_fg_exit_log(void) {
    if (count.made + count.without) log_counts(1);
    count = {};
}

extern "C" void vk_fg_release(void) {
    vkDeviceWaitIdle(vk_ctx()->device);
    vk_fg_exit_log();
    take_down();
    ngx_dlssg_release();
    fg_pq_release();
    fg_pictures_release();
    fg_times_release();
    now = {.window = now.window}, shown = {};
}
