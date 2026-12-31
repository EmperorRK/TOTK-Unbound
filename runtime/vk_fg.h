// Frame generation: a frame between the last one and this one, shown before this one. AMD's FSR 3 makes it
// (third_party/FidelityFX), or NVIDIA's DLSS (ngx.h), which can also make two or three. A plain C interface in front of C++.
//
// Three calls a frame, into the replay's command buffers, no pass open and what they read written (vk_dlaa.c finds the
// places): vk_fg_prepare at the end of the scene, vk_fg_hudless before the first draw of the HUD, vk_fg_generate once the
// window's texture is finished. A frame that misses one of them gets none in between, nor does the next one have a past.
// One thread at a time, but where it says otherwise.
#pragma once
#include <stdint.h>
#include <vulkan/vulkan.h>

#ifdef __cplusplus
extern "C" {
#endif

// ---- the setting (frame_gen; live)
typedef enum { VK_FG_OFF, VK_FG_FSR3, VK_FG_DLSS } VkFgEngine;
VkFgEngine vk_fg_engine(void);    // any thread
int vk_fg_dlss_missing(void);     // for the menu, as vk_upscaler_missing: 0 when DLSS can be picked
int vk_fg_dlss_most(void);        // the most pictures it shows for one of the game's: 2 until the driver was asked
int vk_fg_wants_dlss(void);       // it was DLSS at the start; the device and the driver are asked for it only then
int vk_fg_mult(void);             // pictures shown for each of the game's: 1 to 4, no more than the GPU can do; any thread
int vk_fg_active(void);           // it is set, can run here and has not failed; any thread
int vk_fg_wanted(void);           // and the coming frame is to have one in between
void vk_fg_menu(int open);        // the game's thread: the map, a menu or a fade is open, so there is nothing to make
void vk_fg_release(void);         // the device is about to go

// ---- the frame
typedef struct {
    VkImage depth, mv;            // the scene's D32F depth and R16G16F motion (SceneSize.motion), w x h, level 0, layer 0
    VkImageView depth_view, mv_view;
    uint32_t w, h, ow, oh;        // the scene; the window's texture
    float jx, jy;                 // the scene's shift in its pixels, which the depth has and the motion has not
    // the camera, of vk_fg_camera
    float near_m, far_m, fov_y;   // metres; radians from top to bottom
    int inverted, infinite;       // the near plane has depth 1; far_m stands for no end
    float pos[3], up[3], right[3], fwd[3];
    float vp[16], proj[16];       // view-projection and projection, row after row; not shifted
    int reset;                    // the last frame showed something else
} VkFgScene;
// Fills in the camera from rows 0 .. 10 of the game's camera block (cam_jitter.h). minus_w: clip space goes from -w, as NVN can be
// told to; dr: the viewport's depth range. 1: the camera jumped since the last call. (fg_camera.c)
int vk_fg_camera(const float *rows, int minus_w, const float dr[2], VkFgScene *s);

int vk_fg_prepare(VkCommandBuffer cb, const VkFgScene *s);   // 1: the frame can have one
// hdr: the display is, and src, the game's float picture, is what the present will read
int vk_fg_hudless(VkCommandBuffer cb, VkImage src, VkFormat fmt, uint32_t level, uint32_t layer, uint32_t w, uint32_t h, int hdr);
// win: the window's texture, or src again, now with the HUD, with hdr. fence: the timeline value of cb's submission;
// frame: the present's number. 1: made
int vk_fg_generate(VkCommandBuffer cb, uint64_t fence, uint64_t frame, VkImage win, VkFormat fmt, uint32_t w, uint32_t h);
void vk_fg_frame(void);           // the frame is over

// ---- the present (vk_backend.c), after vk_fg_frame
// The frames between the last one and `presented`, oldest first, in GENERAL and as large: how many, 0 to 3
int vk_fg_present_gens(VkImage presented, VkImage out[3], VkFormat *fmt);
// TOTK_FG_TEST=1 shows the frames in between alone, =2 the pictures before the HUD: 1, and the picture to show
int vk_fg_present_swap(VkImage *img, VkFormat *fmt);

// ---- what it costs (fg_times.c). Marks go around each step; FG_T_MV0 comes first in the frame
enum { FG_T_MV0, FG_T_MV1, FG_T_PREP0, FG_T_PREP1, FG_T_HL0, FG_T_HL1, FG_T_FI0, FG_T_FI1, FG_T_N };
void vk_fg_mark(VkCommandBuffer cb, int which);
void vk_fg_cpu(uint64_t ns);      // time spent on recording for it
void vk_fg_exit_log(void);

#ifdef __cplusplus
}
#endif
