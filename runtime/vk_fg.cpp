// See vk_fg.h. AMD's frame interpolation and its optical flow, from the FidelityFX SDK 1.1.4, called one by one. The SDK
// would rather own the swapchain, which it can only on Windows, and which would go around the port's present.
//
// The interpolation works on the bytes of the window's texture. On an HDR display it would work on the game's float picture,
// but vk_fg_wanted keeps it off there until somebody has seen it on one.
#include "vk_fg.h"

#include <stdlib.h>
#include <string.h>

#include <FidelityFX/host/ffx_frameinterpolation.h>
#include <FidelityFX/host/ffx_opticalflow.h>

#include "ffx_host.h"
#include "fg_pictures.h"
extern "C" {
#include "cfg.h"
#include "fg_times.h"
#include "host.h"
#include "ngx.h"
#include "vk_cfx.h"
#include "vk_rec.h"
}

// ---- the setting
// Packed into 4 bits of `known`: bits 0..1 = VkFgEngine, bits 2..3 = mult - 2 (0=2x, 1=3x, 2=4x).
static uint64_t read_fg_setting(void) {
    static uint64_t known;
    const uint64_t version = (uint64_t)cfg_version() + 1;
    uint64_t k = __atomic_load_n(&known, __ATOMIC_RELAXED);
    if (k >> 4 != version) {
        const char *v = cfg_value("TOTK_FRAME_GEN");
        int eng = VK_FG_OFF, mult = 2;
        if (!strcmp(v, "fsr3")) eng = VK_FG_FSR3, mult = 2;
        else if (!strcmp(v, "dlss")) eng = VK_FG_DLSS, mult = 2;
        else if (!strcmp(v, "dlss_3x")) eng = VK_FG_DLSS, mult = 3;
        else if (!strcmp(v, "dlss_4x")) eng = VK_FG_DLSS, mult = 4;
        const uint64_t packed = (uint64_t)(eng & 3) | ((uint64_t)((mult - 2) & 3) << 2);
        if ((k & 15) != packed || (!k && strcmp(v, "off")))
            rt_log("fg: frame_gen = %s%s", v, eng != VK_FG_OFF || !strcmp(v, "off") ? "" : ", which nothing here answers to: off");
        k = (version << 4) | packed;
        __atomic_store_n(&known, k, __ATOMIC_RELAXED);
    }
    return k & 15;
}

extern "C" VkFgEngine vk_fg_engine(void) { return (VkFgEngine)(read_fg_setting() & 3); }

extern "C" int vk_fg_wants_dlss(void) {
    static int wanted = -1;
    if (wanted < 0) wanted = vk_fg_engine() == VK_FG_DLSS;
    return wanted;
}

extern "C" int vk_fg_mult(void) {
    const uint64_t s = read_fg_setting();
    const VkFgEngine eng = (VkFgEngine)(s & 3);
    int mult = (int)((s >> 2) & 3) + 2;
    if (eng == VK_FG_FSR3) return 2;
    if (eng == VK_FG_DLSS) {
        const int cap = ngx_dlssg_max_mult();
        if (mult > cap) mult = cap;
        return mult < 2 ? 2 : mult;
    }
    return 1;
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
    // this frame
    int prepared, reset;
    VkFgEngine engine;           // engine picked for this frame
    int gen_count;               // 1..FG_MAX_GEN
    float ms, near_m, far_m, fov_y, jx, jy;
    float cam_pos[3], cam_up[3], cam_right[3], cam_fwd[3];
    float vp[16], prev_vp[16], proj[16];
    int has_prev_vp;
    VkImage depth_img, mv_img;
    VkImageView depth_view, mv_view;
    int has_picture, hdr;
    FgPictures picture;
    VkFormat hdr_format;
    VkImage made_for;            // the window's texture whose frame has one in between
} now = {.window = VK_FORMAT_R8G8B8A8_UNORM};

static struct {
    VkImage made[FG_MAX_GEN], made_for, before;
    int made_count;
    VkFormat made_format, before_format;
} shown;   // the last frame's, for the present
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
static int dlss_failed;
extern "C" int vk_fg_active(void) {
    const VkFgEngine e = vk_fg_engine();
    if (e == VK_FG_FSR3) return !__atomic_load_n(&amd.failed, __ATOMIC_RELAXED);
    if (e == VK_FG_DLSS) return ngx_dlssg_available() && !__atomic_load_n(&dlss_failed, __ATOMIC_RELAXED);
    return 0;
}
extern "C" void vk_fg_menu(int open) { __atomic_store_n(&menu_open, open, __ATOMIC_RELAXED); }

// HDR10 output is preserved when either FSR 3 or DLSS Frame Generation is active: both operate on the game's
// RGBA16F linear HDR picture and the present thread PQ-encodes both generated and real frames.
extern "C" int vk_fg_wanted(void) {
    if (!vk_fg_active()) return 0;
    return !__atomic_load_n(&menu_open, __ATOMIC_RELAXED);
}

static int fail(void) {
    if (now.engine == VK_FG_DLSS) return __atomic_store_n(&dlss_failed, 1, __ATOMIC_RELAXED), 0;
    return __atomic_store_n(&amd.failed, 1, __ATOMIC_RELAXED), 0;
}

// ---- the end of the scene
extern "C" int vk_fg_prepare(VkCommandBuffer cb, const VkFgScene *s) {
    const VkFgEngine eng = vk_fg_engine();
    if (eng == VK_FG_OFF) return 0;
    now.engine = eng;
    now.gen_count = vk_fg_mult() - 1;
    if (now.gen_count < 1) now.gen_count = 1;
    if (now.gen_count > FG_MAX_GEN) now.gen_count = FG_MAX_GEN;

    const uint64_t t = kern_now_ns(), took = now.at ? t - now.at : 0;
    now.at = t, now.ms = took && took < 100000000 ? (float)(took / 1e6) : 16.67f;   // after a pause as at 60 fps
    const bool resized = s->w != now.w || s->h != now.h;   // what is kept of the last frame has its size
    now.w = s->w, now.h = s->h, now.near_m = s->near_m, now.far_m = s->far_m, now.fov_y = s->fov_y;
    now.jx = s->jx, now.jy = s->jy;
    memcpy(now.cam_pos, s->pos, sizeof s->pos), memcpy(now.cam_up, s->up, sizeof s->up);
    memcpy(now.cam_right, s->right, sizeof s->right), memcpy(now.cam_fwd, s->fwd, sizeof s->fwd);
    if (now.has_prev_vp) memcpy(now.prev_vp, now.vp, sizeof now.prev_vp);
    else memcpy(now.prev_vp, s->vp, sizeof now.prev_vp);
    memcpy(now.vp, s->vp, sizeof now.vp);
    memcpy(now.proj, s->proj, sizeof now.proj);
    now.depth_img = s->depth, now.mv_img = s->mv;
    now.depth_view = s->depth_view, now.mv_view = s->mv_view;

    if (eng == VK_FG_DLSS) {
        if (!ngx_dlssg_available() || __atomic_load_n(&dlss_failed, __ATOMIC_RELAXED)) return 0;
        if (resized && now.past) count.resized++;
        now.reset = s->reset || resized || !now.past || !now.has_prev_vp;
        now.has_prev_vp = 1;
        return now.prepared = 1;
    }

    if (amd.failed) return 0;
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
    now.has_prev_vp = 1;
    return now.prepared = 1;
}

// ---- before the HUD
extern "C" int vk_fg_hudless(VkCommandBuffer cb, VkImage src, VkFormat fmt, uint32_t level, uint32_t layer, uint32_t w, uint32_t h, int hdr) {
    if (!now.prepared) return 0;
    if (now.engine == VK_FG_FSR3 && amd.failed) return 0;
    if (now.engine == VK_FG_DLSS && __atomic_load_n(&dlss_failed, __ATOMIC_RELAXED)) return 0;
    vk_fg_mark(cb, FG_T_HL0);
    if (!fg_pictures_take(cb, src, fmt, level, layer, w, h, hdr, now.gen_count, &now.picture)) return fail();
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
    d.cameraNear = now.near_m, d.cameraFar = now.far_m, d.cameraFovAngleVertical = now.fov_y, d.viewSpaceToMetersFactor = 1;
    return ffxFrameInterpolationDispatch(&amd.frames, &d);
}

static VkImageView temp_view(VkImage img, VkFormat fmt) {
    const VkImageViewCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = img, .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                      .format = fmt, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    VkImageView v = VK_NULL_HANDLE;
    return vkCreateImageView(vk_ctx()->device, &ci, NULL, &v) == VK_SUCCESS ? v : VK_NULL_HANDLE;
}

extern "C" int vk_fg_generate(VkCommandBuffer cb, uint64_t fence, uint64_t frame, VkImage win, VkFormat fmt, uint32_t w, uint32_t h) {
    if (!now.has_picture) return 0;
    if (now.engine == VK_FG_DLSS) {
        if (__atomic_load_n(&dlss_failed, __ATOMIC_RELAXED) || w != now.picture.w || h != now.picture.h) return 0;
        VkImageView fin_view = VK_NULL_HANDLE;
        const VkFormat fin_fmt = now.hdr ? now.picture.before_format : bytes_of(fmt);
        VkImage finished = now.hdr ? fg_pictures_finished(cb, &now.picture, win, fmt, &fin_view) : win;
        int owned_view = 0;
        if (!fin_view) {
            fin_view = temp_view(finished, fin_fmt);
            if (!fin_view) return fail();
            owned_view = 1;
        }
        NgxDlssgFrame df = {};
        df.color = {finished, fin_view, fin_fmt};
        df.hudless = {now.picture.before_hud, now.picture.before_view, now.picture.before_format};
        df.depth = {now.depth_img, now.depth_view, VK_FORMAT_D32_SFLOAT};
        df.motion = {now.mv_img, now.mv_view, VK_FORMAT_R16G16_SFLOAT};
        df.count = now.picture.count;
        for (int k = 0; k < df.count; k++) df.out[k] = {now.picture.made[k], now.picture.made_view[k], now.picture.made_format};
        df.w = w, df.h = h, df.rw = now.w, df.rh = now.h;
        df.hdr = now.hdr, df.reset = now.reset;
        memcpy(df.vp, now.vp, sizeof df.vp), memcpy(df.prev_vp, now.prev_vp, sizeof df.prev_vp), memcpy(df.proj, now.proj, sizeof df.proj);
        memcpy(df.cam_pos, now.cam_pos, sizeof df.cam_pos), memcpy(df.cam_up, now.cam_up, sizeof df.cam_up);
        memcpy(df.cam_right, now.cam_right, sizeof df.cam_right), memcpy(df.cam_fwd, now.cam_fwd, sizeof df.cam_fwd);
        df.near_m = now.near_m, df.far_m = now.far_m, df.fov_y = now.fov_y, df.jx = now.jx, df.jy = now.jy;
        vk_fg_mark(cb, FG_T_FI0);
        rec_drain();
        const int ok = ngx_dlssg_dispatch(cb, &df);
        vk_cfx_barrier(cb);
        vk_fg_mark(cb, FG_T_FI1);
        if (owned_view) vk_defer_view(fin_view);
        if (!ok) return fail();
        if (!count.made) rt_log("fg: DLSS-FG (%dx%s) first frame: %ux%u, from a scene of %ux%u", df.count + 1, now.hdr ? ", HDR" : "", w, h, now.w, now.h);
        count.made++, count.afresh += now.reset;
        fg_pictures_shoot(cb, fence, frame, &now.picture, win, fmt);
        now.made_for = win;
        return 1;
    }

    if (amd.failed || !window_fits(fmt, w, h)) return 0;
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
    if (!count.made) rt_log("fg: FSR 3 (%s) first frame in between: %ux%u, from a scene of %ux%u", now.hdr ? "HDR" : "SDR", w, h, now.w, now.h);
    count.made++, count.afresh += now.reset;
    fg_pictures_shoot(cb, fence, frame, &now.picture, win, fmt);
    now.made_for = win;
    return 1;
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
    if (made) {
        shown.made_count = now.picture.count;
        for (int k = 0; k < shown.made_count; k++) shown.made[k] = now.picture.made[k];
        shown.made_format = now.picture.made_format, shown.made_for = now.made_for;
    }
    if (now.has_picture) shown.before = now.picture.before_hud, shown.before_format = now.picture.before_format, fg_pictures_turn();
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
    if (test() || !shown.made_count || presented != shown.made_for) return 0;
    for (int k = 0; k < shown.made_count; k++) out[k] = shown.made[k];
    if (fmt) *fmt = shown.made_format;
    return shown.made_count;
}

extern "C" VkImage vk_fg_present_gen(VkImage presented, VkFormat *fmt) {
    VkImage out[3] = {};
    return vk_fg_present_gens(presented, out, fmt) ? out[0] : VK_NULL_HANDLE;
}

extern "C" int vk_fg_present_swap(VkImage *img, VkFormat *fmt) {
    const VkImage i = test() == 1 ? shown.made[0] : test() == 2 ? shown.before : VK_NULL_HANDLE;
    if (!i) return 0;
    *img = i, *fmt = test() == 1 ? shown.made_format : shown.before_format;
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
    fg_pictures_release();
    fg_times_release();
    now = {.window = now.window}, shown = {};
}
