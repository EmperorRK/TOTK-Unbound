// HDR for DLSS frame generation: NVIDIA's library takes the display's ten-bit PQ codes and no linear light, so the two
// pictures it reads are encoded for it, and what it makes is decoded again. Images in GENERAL, no pass open.
#pragma once
#include "vk.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct { VkImage image; VkImageView view; } FgPqImage;
typedef struct { FgPqImage finished, before_hud, made[3]; } FgPq;   // all FG_PQ_FORMAT
#define FG_PQ_FORMAT VK_FORMAT_A2B10G10R10_UNORM_PACK32

// Encodes both pictures, and has room for `count` of the library's. 0: not possible, said why
int fg_pq_encode(VkCommandBuffer cb, VkImageView finished, VkImageView before_hud, uint32_t w, uint32_t h, int count, FgPq *out);
// The library's pictures into made[], RGBA16F images of the same size
void fg_pq_decode(VkCommandBuffer cb, const VkImageView *made, int count);
void fg_pq_release(void);             // the device is idle

#ifdef __cplusplus
}
#endif
