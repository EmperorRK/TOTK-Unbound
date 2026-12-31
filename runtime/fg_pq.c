// See fg_pq.h.
#include "fg_pq.h"

#include "fg_from_pq_spv.h"
#include "fg_to_pq_spv.h"
#include "host.h"
#include "vk_cfx.h"
#include "vk_hdr.h"

enum { FINISHED, BEFORE_HUD, MADE, IMAGES = MADE + 3 };
static VkCfxImg pq[IMAGES];
static VkCfxPipe to_pq, from_pq;
static struct { float white, peak; } nits;   // of the pictures in pq: a change between the two passes must not show

static void run(VkCommandBuffer cb, VkPipeline p, VkImageView from, VkImageView to) {
    vk_cfx_run(cb, p, &(VkCfxArgs){.src = {from}, .dst = {to}, .pc = &nits, .pc_bytes = sizeof nits}, (pq[0].w + 7) / 8, (pq[0].h + 7) / 8);
}

int fg_pq_encode(VkCommandBuffer cb, VkImageView finished, VkImageView before_hud, uint32_t w, uint32_t h, int count, FgPq *out) {
    vk_cfx_lock();
    const VkPipeline p = vk_cfx_pipe(&to_pq, fg_to_pq_spv, sizeof fg_to_pq_spv, "HDR for DLSS frame generation");
    int ok = p && vk_cfx_pipe(&from_pq, fg_from_pq_spv, sizeof fg_from_pq_spv, "HDR for DLSS frame generation");
    for (int i = 0; i < MADE + count && ok; i++) ok = vk_cfx_image(&pq[i], w, h, FG_PQ_FORMAT, NULL);
    if (ok) {
        const HdrNits n = vk_hdr_nits();
        nits.white = n.ui, nits.peak = n.peak;
        vk_cfx_barrier(cb);
        run(cb, p, finished, pq[FINISHED].view);
        run(cb, p, before_hud, pq[BEFORE_HUD].view);
        vk_cfx_barrier(cb);
        out->finished = (FgPqImage){pq[FINISHED].img, pq[FINISHED].view};
        out->before_hud = (FgPqImage){pq[BEFORE_HUD].img, pq[BEFORE_HUD].view};
        for (int k = 0; k < count; k++) out->made[k] = (FgPqImage){pq[MADE + k].img, pq[MADE + k].view};
    } else rt_log("fg: no ten-bit HDR pictures of %ux%u for DLSS: no frame generation until the next start", w, h);
    vk_cfx_unlock();
    return ok;
}

void fg_pq_decode(VkCommandBuffer cb, const VkImageView *made, int count) {
    vk_cfx_lock();
    vk_cfx_barrier(cb);
    for (int k = 0; k < count; k++) run(cb, from_pq.pipe, pq[MADE + k].view, made[k]);
    vk_cfx_barrier(cb);
    vk_cfx_unlock();
}

void fg_pq_release(void) {
    for (int i = 0; i < IMAGES; i++) vk_cfx_image_free(&pq[i]);
    vk_cfx_pipe_free(&to_pq), vk_cfx_pipe_free(&from_pq);
}
