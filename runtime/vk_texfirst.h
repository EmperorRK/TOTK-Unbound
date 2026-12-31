// A new image's first moment. Vulkan gives it no defined texels and may write to its memory while it lays it out, and that
// memory can be a target's that is still in use: the game puts its targets of a frame on the same storage. On the Switch a new
// texture simply shows what lies there.
#ifndef VK_TEXFIRST_H
#define VK_TEXFIRST_H
#include "vk_texmove.h"

// The texels of one can be copied into the other as they are: colour, the same size, blocks and storage.
int vkf_alike(const VktTex *a, const VktTex *b);

// The new image x takes from's texels at the place of the replay this thread records, before what follows there uses it.
// 0: it records none, or there is no room; x then has had no first moment yet.
int vkf_take(const VktTex *x, const VktTex *from);

// Lay out x and clear it where nothing else will fill it. Earlier parts of this submission wrote before[n] in the
// same pool. On RADV, initialize x at its first use if it overlaps those writes. Other drivers save and restore
// the overlapping targets around the transition in the upload batch. Returns the number saved.
int vkf_start(const VktTex *x, const VktTex *before, int n);
#endif
