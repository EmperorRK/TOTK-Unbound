// NVIDIA's upscaler, DLSS, through the NGX core that comes with the driver. Nothing of NVIDIA's is compiled in or linked:
// ngx.c loads the core while the game runs and declares the few types of its documented interface it needs.
#pragma once
#include "vk.h"

// Before the device exists: the extensions NGX wants on the instance and on the device, added to a list with room for max.
// ngx_device_exts takes only what the device has.
void ngx_instance_exts(const char **ext, uint32_t *n, uint32_t max);
void ngx_device_exts(const VkExtensionProperties *have, uint32_t nhave, const char **ext, uint32_t *n, uint32_t max);

int ngx_start(void);    // with the device there: 1 when this GPU and driver run DLSS and its library is beside the game
int ngx_ready(void);    // what ngx_start found; 0 before it
int ngx_asked(void);    // 1 once the core was looked for: ngx_ready is then an answer

// One DLSS feature: DLSS set up for a scene size and a picture size. The caller frees it once no GPU work uses it.
typedef struct NgxHandle NgxDlss;
typedef struct {
    uint32_t w, h, ow, oh;   // the scene, the picture made of it
    int preset;              // the model, 1 A to 13 M; 0: the one NVIDIA recommends for the size
    int fixed_exposure;      // 0: DLSS works out the exposure from the picture
} NgxDlssSetup;
NgxDlss *ngx_dlss_make(VkCommandBuffer cb, const NgxDlssSetup *s, unsigned *error);
void ngx_dlss_free(NgxDlss *d);
int ngx_dlss_mode(uint32_t w, uint32_t ow);          // NVIDIA's number of the mode: 0 Performance, 1 Balanced, 2 Quality,
                                                     // 3 Ultra Performance, 5 DLAA
int ngx_dlss_preset(const NgxDlssSetup *s);          // the model used, 1 A to 13 M

typedef struct { VkImage image; VkImageView view; VkFormat format; } NgxImage;
typedef struct {
    NgxImage color, depth, motion, out;   // level 0, layer 0 of the views; all in GENERAL
    NgxImage bias;                        // where to trust this frame over the history (R8); image 0: nowhere
    uint32_t w, h, ow, oh;
    float jitter[2], ms;                  // the scene's offset in its pixels; the time since the last frame
    int reset;                            // a new scene: no history
} NgxDlssFrame;
unsigned ngx_dlss_run(VkCommandBuffer cb, NgxDlss *d, const NgxDlssFrame *f);   // 0, or the error

// ---- DLSS Frame Generation (nvngx_dlssg.dll, 2x on RTX 40+, 3x/4x Multi Frame Generation on RTX 50)
int ngx_dlssg_available(void);       // 1 when nvngx_dlssg.dll + driver support DLSS-FG
int ngx_dlssg_max_mult(void);        // 2 on RTX 40, up to 4 on RTX 50 (MultiFrameCountMax + 1)
void ngx_dlssg_release(void);        // device idle

typedef struct {
    NgxImage color, hudless, depth, motion;   // color/hudless at output w x h; depth/motion at render rw x rh
    NgxImage out[3];                          // 1..3 generated frames at w x h (GENERAL, storage)
    int count;                                // 1 for 2x, 2 for 3x, 3 for 4x
    uint32_t w, h, rw, rh;
    int hdr, reset;
    float vp[16], prev_vp[16], proj[16];      // row-major 4x4 camera matrices
    float cam_pos[3], cam_up[3], cam_right[3], cam_fwd[3];
    float near_m, far_m, fov_y;
    int inverted;                    // the near plane has depth 1
} NgxDlssgFrame;
int ngx_dlssg_dispatch(VkCommandBuffer cb, const NgxDlssgFrame *f);   // 1: recorded; 0: this frame has no camera; -1: failed for good
