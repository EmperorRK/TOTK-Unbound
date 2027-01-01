// Intel XeSS Super Resolution as an engine of the scene upscaler (vk_dlaa.c; scene_upscaler = xess), through
// libxess.dll loaded at run time from beside totk.exe. On Windows; elsewhere none of this does a thing.
// Nothing of Intel's is compiled in or linked except the MIT API headers in runtime/third_party/xess/.
#pragma once
#include "vk.h"

int vk_xess_wanted(void);            // the settings asked for it at the start, whether this GPU can or not
int vk_xess_tried(void);             // vk_xess_init has looked for it
int vk_xess_available(void);         // and created a context on this device
const char *vk_xess_version(void);   // such as "XeSS 3.0.2"; "" when not loaded

// In this order: before the instance, before the device, once the device exists, and before it goes.
void vk_xess_instance_exts(const char **ext, uint32_t *n, uint32_t max);
void vk_xess_device_exts(VkInstance inst, VkPhysicalDevice phys, const VkExtensionProperties *have, uint32_t nhave,
                         const char **ext, uint32_t *n, uint32_t max);
void vk_xess_device_features(VkInstance inst, VkPhysicalDevice phys, VkPhysicalDeviceFeatures2 *features);
void vk_xess_init(void);
void vk_xess_release(void);          // also without an init

typedef struct {
    VkImage image;
    VkImageView view;
    VkFormat format;
    uint32_t width, height;
} VkXessImage;

typedef struct {
    VkXessImage color;               // the scene in linear HDR light (R11G11B10F or RGBA16F)
    VkXessImage depth;               // D32F, 0 near to 1 far (depth aspect)
    VkXessImage mv;                  // RG16F, in pixels of the scene, free of jitter
    VkXessImage reactive;            // optional R8 responsive pixel mask (image == VK_NULL_HANDLE: none)
    VkXessImage out;                 // RGBA16F, storage image
    float jx, jy;                    // Halton jitter in scene pixels, y down
    int reset;                       // 1: drop history
} VkXessDispatch;

// Dispatches XeSS into cb on the recorder thread (rec_custom) when cb is owned by the recorder, else immediately.
// All images start and end in GENERAL (inputs transition to SHADER_READ_ONLY_OPTIMAL around xessVKExecute).
// Returns 0 once a failure has occurred (permanent for this run).
int vk_xess_dispatch(VkCommandBuffer cb, const VkXessDispatch *d);
