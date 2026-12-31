// Intel XeSS Super Resolution over Vulkan (vk_xess.h): runtime-loaded libxess.dll from beside totk.exe,
// inspired by SavageWindRecomp's runtime/nvn/vulkan/xess.cpp (MIT). Runs on any DP4a / SM 6.4 GPU (XMX on Intel Arc).
//
// VK_REC_IMPL is defined here so the barriers recorded inside the recorder-thread callback call vkCmdPipelineBarrier2
// directly instead of re-entering the recorder queue.
#define VK_REC_IMPL
#include "vk_xess.h"

#include "cfg.h"
#include "host.h"
#include "vk_rec.h"

#ifndef _WIN32
int vk_xess_wanted(void) { return 0; }
int vk_xess_tried(void) { return 0; }
int vk_xess_available(void) { return 0; }
const char *vk_xess_version(void) { return ""; }
void vk_xess_instance_exts(const char **ext, uint32_t *n, uint32_t max) { (void)ext, (void)n, (void)max; }
void vk_xess_device_exts(VkInstance inst, VkPhysicalDevice phys, const VkExtensionProperties *have, uint32_t nhave,
                         const char **ext, uint32_t *n, uint32_t max) {
    (void)inst, (void)phys, (void)have, (void)nhave, (void)ext, (void)n, (void)max;
}
void vk_xess_device_features(VkInstance inst, VkPhysicalDevice phys, VkPhysicalDeviceFeatures2 *features) {
    (void)inst, (void)phys, (void)features;
}
void vk_xess_init(void) {}
void vk_xess_release(void) {}
int vk_xess_dispatch(VkCommandBuffer cb, const VkXessDispatch *d) { return (void)cb, (void)d, 0; }
#else
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>

#define XESS_TYPES_ONLY
#include <stdbool.h>
#include "third_party/xess/xess.h"
#include "third_party/xess/xess_vk.h"

typedef xess_result_t (*pfn_xessGetVersion)(xess_version_t *);
typedef xess_result_t (*pfn_xessVKGetRequiredInstanceExtensions)(uint32_t *, const char *const **, uint32_t *);
typedef xess_result_t (*pfn_xessVKGetRequiredDeviceExtensions)(VkInstance, VkPhysicalDevice, uint32_t *, const char *const **);
typedef xess_result_t (*pfn_xessVKGetRequiredDeviceFeatures)(VkInstance, VkPhysicalDevice, void **);
typedef xess_result_t (*pfn_xessVKCreateContext)(VkInstance, VkPhysicalDevice, VkDevice, xess_context_handle_t *);
typedef xess_result_t (*pfn_xessVKInit)(xess_context_handle_t, const xess_vk_init_params_t *);
typedef xess_result_t (*pfn_xessVKExecute)(xess_context_handle_t, VkCommandBuffer, const xess_vk_execute_params_t *);
typedef xess_result_t (*pfn_xessDestroyContext)(xess_context_handle_t);
typedef xess_result_t (*pfn_xessSetLoggingCallback)(xess_context_handle_t, xess_logging_level_t, xess_app_log_callback_t);
typedef xess_result_t (*pfn_xessGetJitterScale)(xess_context_handle_t, float *, float *);
typedef xess_result_t (*pfn_xessSetVelocityScale)(xess_context_handle_t, float, float);

static struct {
    int tried, loaded;
    HMODULE dll;
    char version[48];
    pfn_xessGetVersion get_version;
    pfn_xessVKGetRequiredInstanceExtensions inst_ext;
    pfn_xessVKGetRequiredDeviceExtensions dev_ext;
    pfn_xessVKGetRequiredDeviceFeatures dev_feat;
    pfn_xessVKCreateContext create;
    pfn_xessVKInit init;
    pfn_xessVKExecute execute;
    pfn_xessDestroyContext destroy;
    pfn_xessSetLoggingCallback set_log;
    pfn_xessGetJitterScale jitter_scale;
    pfn_xessSetVelocityScale set_velocity_scale;
} lib;

static struct {
    xess_context_handle_t ctx;
    uint32_t ow, oh, iw, ih;
    int quality;
    int reactive_init;
    int failed;   // atomic: written by recorder thread on failure, read by replay thread
} X = {.quality = -1};

int vk_xess_wanted(void) { return vk_upscaler_engine() == UPSCALER_XESS; }
int vk_xess_tried(void) { return lib.tried; }
int vk_xess_available(void) { return vk_xess_wanted() && X.ctx != NULL && !__atomic_load_n(&X.failed, __ATOMIC_RELAXED); }
const char *vk_xess_version(void) { return lib.loaded ? lib.version : ""; }

static const char *result_name(xess_result_t r) {
    switch (r) {
    case XESS_RESULT_SUCCESS: return "success";
    case XESS_RESULT_WARNING_OLD_DRIVER: return "old driver";
    case XESS_RESULT_ERROR_UNSUPPORTED_DEVICE: return "unsupported device (SM 6.4 / DP4a needed)";
    case XESS_RESULT_ERROR_UNSUPPORTED_DRIVER: return "unsupported driver";
    case XESS_RESULT_ERROR_UNINITIALIZED: return "uninitialized";
    case XESS_RESULT_ERROR_INVALID_ARGUMENT: return "invalid argument";
    case XESS_RESULT_ERROR_DEVICE_OUT_OF_MEMORY: return "out of GPU memory";
    case XESS_RESULT_ERROR_DEVICE: return "device error";
    case XESS_RESULT_ERROR_UNSUPPORTED: return "unsupported";
    case XESS_RESULT_ERROR_CANT_LOAD_LIBRARY: return "cannot load library";
    default: return "error";
    }
}

static void xess_log_cb(const char *msg, xess_logging_level_t level) {
    static char last[512];
    static int logged;
    if (!msg || !strcmp(msg, last) || logged >= 24) return;
    snprintf(last, sizeof last, "%s", msg);
    logged++;
    rt_log("xess: %s: %s", level >= XESS_LOGGING_LEVEL_ERROR ? "error" : level >= XESS_LOGGING_LEVEL_WARNING ? "warning" : "info", msg);
}

static int load_lib(void) {
    if (lib.tried) return lib.loaded;
    lib.tried = 1;
    static const wchar_t name[] = L"libxess.dll";
    static wchar_t path[32768 + 32];
    DWORD n = GetModuleFileNameW(NULL, path, 32768);
    if (!n || n >= 32768) return 0;
    while (n && path[n - 1] != L'\\') n--;
    memcpy(path + n, name, sizeof name);
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) {
        rt_log("xess: libxess.dll not found beside totk.exe: scene upscaler off");
        return 0;
    }
    lib.dll = LoadLibraryExW(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!lib.dll) {
        rt_log("xess: cannot load libxess.dll (error %lu): scene upscaler off", GetLastError());
        return 0;
    }
#define GOT(sym, dst)                                                                                       \
    if (!(lib.dst = (typeof(lib.dst))(void *)GetProcAddress(lib.dll, sym))) {                               \
        rt_log("xess: libxess.dll lacks %s: scene upscaler off", sym);                                      \
        FreeLibrary(lib.dll), lib.dll = NULL;                                                               \
        return 0;                                                                                           \
    }
    GOT("xessGetVersion", get_version)
    GOT("xessVKGetRequiredInstanceExtensions", inst_ext)
    GOT("xessVKGetRequiredDeviceExtensions", dev_ext)
    GOT("xessVKGetRequiredDeviceFeatures", dev_feat)
    GOT("xessVKCreateContext", create)
    GOT("xessVKInit", init)
    GOT("xessVKExecute", execute)
    GOT("xessDestroyContext", destroy)
    GOT("xessSetLoggingCallback", set_log)
    GOT("xessGetJitterScale", jitter_scale)
    GOT("xessSetVelocityScale", set_velocity_scale)
#undef GOT
    xess_version_t v = {0};
    if (lib.get_version(&v) == XESS_RESULT_SUCCESS) {
        snprintf(lib.version, sizeof lib.version, "XeSS %u.%u.%u", v.major, v.minor, v.patch);
        rt_log("xess: libxess.dll %u.%u.%u loaded", v.major, v.minor, v.patch);
    } else {
        snprintf(lib.version, sizeof lib.version, "XeSS");
    }
    return lib.loaded = 1;
}

static void add_ext(const char *name, const char **ext, uint32_t *n, uint32_t max) {
    for (uint32_t i = 0; i < *n; i++)
        if (!strcmp(ext[i], name)) return;
    if (*n < max) ext[(*n)++] = name;
}

void vk_xess_instance_exts(const char **ext, uint32_t *n, uint32_t max) {
    if (!vk_xess_wanted() || !load_lib()) return;
    uint32_t count = 0, min_api = 0;
    const char *const *names = NULL;
    if (lib.inst_ext(&count, &names, &min_api) != XESS_RESULT_SUCCESS) return;
    for (uint32_t i = 0; i < count; i++) add_ext(names[i], ext, n, max);
}

void vk_xess_device_exts(VkInstance inst, VkPhysicalDevice phys, const VkExtensionProperties *have, uint32_t nhave,
                         const char **ext, uint32_t *n, uint32_t max) {
    if (!vk_xess_wanted() || !load_lib() || !inst || !phys) return;
    uint32_t count = 0;
    const char *const *names = NULL;
    if (lib.dev_ext(inst, phys, &count, &names) != XESS_RESULT_SUCCESS) return;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t k = 0;
        while (k < nhave && strcmp(have[k].extensionName, names[i])) k++;
        if (k < nhave) add_ext(names[i], ext, n, max);
        else rt_log("xess: the device lacks %s, which XeSS asks for", names[i]);
    }
}

void vk_xess_device_features(VkInstance inst, VkPhysicalDevice phys, VkPhysicalDeviceFeatures2 *features) {
    if (!vk_xess_wanted() || !load_lib() || !inst || !phys || !features) return;
    void *chain = features;
    const xess_result_t r = lib.dev_feat(inst, phys, &chain);
    if (r != XESS_RESULT_SUCCESS) rt_log("xess: device features query: %s (%d)", result_name(r), (int)r);
}

void vk_xess_init(void) {
    if (!vk_xess_wanted() || !load_lib()) return;
    if (X.ctx) return;
    const VkCtx *c = vk_ctx();
    const xess_result_t r = lib.create(c->instance, c->phys, c->device, &X.ctx);
    if (r == XESS_RESULT_WARNING_OLD_DRIVER)
        rt_log("xess: the driver is older than XeSS wants: running anyway (updating the driver improves XeSS)");
    else if (r != XESS_RESULT_SUCCESS) {
        rt_log("xess: context creation failed: %s (%d)", result_name(r), (int)r);
        X.ctx = NULL;
        return;
    }
    lib.set_log(X.ctx, XESS_LOGGING_LEVEL_WARNING, xess_log_cb);
    float jx = 0, jy = 0;
    if (lib.jitter_scale(X.ctx, &jx, &jy) == XESS_RESULT_SUCCESS)
        rt_log("xess: context ready (jitter scale %.3g %.3g)", jx, jy);
    else
        rt_log("xess: context ready");
}

static xess_quality_settings_t pick_quality(uint32_t w, uint32_t ow) {
    if (!ow || w >= ow) return XESS_QUALITY_SETTING_AA;
    const double share = (double)w / (double)ow;
    if (share >= 0.76) return XESS_QUALITY_SETTING_ULTRA_QUALITY;
    if (share >= 0.65) return XESS_QUALITY_SETTING_QUALITY;
    if (share >= 0.57) return XESS_QUALITY_SETTING_BALANCED;
    if (share >= 0.49) return XESS_QUALITY_SETTING_PERFORMANCE;
    return XESS_QUALITY_SETTING_ULTRA_PERFORMANCE;
}

typedef struct {
    VkCommandBuffer cb;
    VkXessDispatch d;
} XessJob;

static int init_for(const VkXessDispatch *d, int quality, int has_reactive) {
    xess_vk_init_params_t ip = {0};
    ip.outputResolution.x = d->out.width;
    ip.outputResolution.y = d->out.height;
    ip.qualitySetting = (xess_quality_settings_t)quality;
    // Linear HDR scene color (no LDR flag), low-res render-size motion vectors, non-inverted depth (0 near, 1 far),
    // auto-exposure enabled, and optional responsive pixel mask (characters/reactive pixels).
    ip.initFlags = XESS_INIT_FLAG_ENABLE_AUTOEXPOSURE | (has_reactive ? XESS_INIT_FLAG_RESPONSIVE_PIXEL_MASK : 0u);
    vk_queue_lock();
    vkDeviceWaitIdle(vk_ctx()->device);
    xess_result_t r = lib.init(X.ctx, &ip);
    if (r != XESS_RESULT_SUCCESS && quality == XESS_QUALITY_SETTING_AA) {
        // Older libxess.dll builds may not support AA (104): fall back to Ultra Quality Plus.
        ip.qualitySetting = XESS_QUALITY_SETTING_ULTRA_QUALITY_PLUS;
        r = lib.init(X.ctx, &ip);
    }
    vk_queue_unlock();
    if (r != XESS_RESULT_SUCCESS) {
        rt_log("xess: init %ux%u -> %ux%u failed: %s (%d)", d->color.width, d->color.height, d->out.width, d->out.height, result_name(r), (int)r);
        return 0;
    }
    X.ow = d->out.width, X.oh = d->out.height, X.iw = d->color.width, X.ih = d->color.height;
    X.quality = quality, X.reactive_init = has_reactive;
    rt_log("xess: initialized %ux%u -> %ux%u (quality %d, reactive %d)", X.iw, X.ih, X.ow, X.oh, (int)ip.qualitySetting, has_reactive);
    return 1;
}

static xess_vk_image_view_info to_xess_view(const VkXessImage *im, VkImageAspectFlags aspect) {
    return (xess_vk_image_view_info){
        .imageView = im->view,
        .image = im->image,
        .subresourceRange = {aspect, 0, 1, 0, 1},
        .format = im->format,
        .width = im->width,
        .height = im->height,
    };
}

// Runs on the recorder thread (via rec_custom) so the replay thread never stalls waiting for XeSS command recording.
static void xess_run(void *arg) {
    const XessJob *j = arg;
    const VkXessDispatch *d = &j->d;
    if (!X.ctx || __atomic_load_n(&X.failed, __ATOMIC_RELAXED)) return;
    const int quality = (int)pick_quality(d->color.width, d->out.width);
    const int has_reactive = d->reactive.image != VK_NULL_HANDLE;
    if (X.ow != d->out.width || X.oh != d->out.height || X.quality != quality || X.reactive_init != has_reactive) {
        if (!init_for(d, quality, has_reactive)) {
            __atomic_store_n(&X.failed, 1, __ATOMIC_RELAXED);
            return;
        }
    } else if (X.iw != d->color.width || X.ih != d->color.height) {
        X.iw = d->color.width, X.ih = d->color.height;
    }

    // Transition inputs from GENERAL to SHADER_READ_ONLY_OPTIMAL; output remains in GENERAL (XeSS requirement).
    struct { VkImage img; VkImageAspectFlags aspect; } ins[4] = {
        {d->color.image, VK_IMAGE_ASPECT_COLOR_BIT},
        {d->depth.image, VK_IMAGE_ASPECT_DEPTH_BIT},
        {d->mv.image, VK_IMAGE_ASPECT_COLOR_BIT},
        {d->reactive.image, VK_IMAGE_ASPECT_COLOR_BIT},
    };
    VkImageMemoryBarrier2 pre[4];
    uint32_t n_in = 0;
    for (int i = 0; i < 4; i++) {
        if (!ins[i].img) continue;
        pre[n_in++] = (VkImageMemoryBarrier2){
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
            .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
            .srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT,
            .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
            .dstAccessMask = VK_ACCESS_2_SHADER_READ_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
            .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = ins[i].img,
            .subresourceRange = {ins[i].aspect, 0, 1, 0, 1},
        };
    }
    vkCmdPipelineBarrier2(j->cb, &(VkDependencyInfo){.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                                                     .imageMemoryBarrierCount = n_in, .pImageMemoryBarriers = pre});

    // Our motion vectors are already in scene pixels (this frame to previous, y down), matching DLSS and FSR 3.
    lib.set_velocity_scale(X.ctx, 1.0f, 1.0f);

    xess_vk_execute_params_t ep = {0};
    ep.colorTexture = to_xess_view(&d->color, VK_IMAGE_ASPECT_COLOR_BIT);
    ep.velocityTexture = to_xess_view(&d->mv, VK_IMAGE_ASPECT_COLOR_BIT);
    ep.depthTexture = to_xess_view(&d->depth, VK_IMAGE_ASPECT_DEPTH_BIT);
    if (has_reactive) ep.responsivePixelMaskTexture = to_xess_view(&d->reactive, VK_IMAGE_ASPECT_COLOR_BIT);
    ep.outputTexture = to_xess_view(&d->out, VK_IMAGE_ASPECT_COLOR_BIT);
    ep.jitterOffsetX = fminf(fmaxf(d->jx, -0.5f), 0.5f);
    ep.jitterOffsetY = fminf(fmaxf(d->jy, -0.5f), 0.5f);
    ep.exposureScale = 1.0f;
    ep.resetHistory = (uint32_t)(d->reset != 0);
    ep.inputWidth = d->color.width;
    ep.inputHeight = d->color.height;

    const xess_result_t r = lib.execute(X.ctx, j->cb, &ep);
    if (r != XESS_RESULT_SUCCESS) {
        rt_log("xess: execute failed: %s (%d): off until the next start", result_name(r), (int)r);
        __atomic_store_n(&X.failed, 1, __ATOMIC_RELAXED);
    }

    // Restore inputs to GENERAL so the rest of the frame sees our layout invariant.
    VkImageMemoryBarrier2 post[4];
    for (uint32_t i = 0; i < n_in; i++) {
        post[i] = pre[i];
        post[i].srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        post[i].srcAccessMask = VK_ACCESS_2_SHADER_READ_BIT;
        post[i].dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        post[i].dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
        post[i].oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        post[i].newLayout = VK_IMAGE_LAYOUT_GENERAL;
    }
    vkCmdPipelineBarrier2(j->cb, &(VkDependencyInfo){.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                                                     .imageMemoryBarrierCount = n_in, .pImageMemoryBarriers = post});
}

int vk_xess_dispatch(VkCommandBuffer cb, const VkXessDispatch *d) {
    if (!X.ctx || __atomic_load_n(&X.failed, __ATOMIC_RELAXED)) return 0;
    const XessJob job = {.cb = cb, .d = *d};
    rec_custom(cb, xess_run, &job, sizeof job);
    return !__atomic_load_n(&X.failed, __ATOMIC_RELAXED);
}

void vk_xess_release(void) {
    if (!X.ctx) return;
    if (vk_ctx()->device) {
        vk_queue_lock();
        vkDeviceWaitIdle(vk_ctx()->device);
        vk_queue_unlock();
    }
    lib.destroy(X.ctx);
    X.ctx = NULL;
    X.ow = X.oh = X.iw = X.ih = 0;
    X.quality = -1;
}
#endif
