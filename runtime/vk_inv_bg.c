// The background of our inventory screens (vk_inv_bg.h). The game draws the inventory's Link, or the item in hand, as a
// scene of its own over the world frame it froze and blurred, then tonemaps that. Our screens (ui/armor_screen.cpp,
// ui/item_screen.cpp) are laid over the finished frame and could only cover Link, so the picture goes in here: as the
// inventory's tonemap pass ends, wherever that scene's depth is still the cleared one (shaders/inv_bg.frag).
#include "vk_inv_bg.h"

#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "gfx.h"
#include "host.h"
#include "inv_bg.h"
#include "inv_bg_spv.h"
#include "inv_cam.h"
#include "msaa_fs_spv.h"
#include "platform/platform.h"
#include "vk.h"
#include "vk_pass.h"
#include "vk_scene.h"

typedef struct {
    float page[4], fit[4];
    float fade;
    int32_t has_picture, linear_out;
    float cleared;
} Push;

static struct {
    PlatMutex lock;
    unsigned page;               // what the menu's side asked for
    float veil, fade;
    unsigned char *px;           // pixels that wait for their upload
    int px_w, px_h, px_new;
    int tried, ok, logged;
    PFN_vkCmdPushDescriptorSetKHR push;
    VkDescriptorSetLayout dsl;
    VkPipelineLayout layout;
    struct { VkFormat fmt; VkPipeline p; } pipe[4];
    VkSampler samp;
    VkImage img;                 // the picture; 1x1 without one, so that binding 1 always has an image
    VmaAllocation mem;
    VkImageView view;
    uint32_t w, h;
    int has;
} G = {.lock = PLAT_MUTEX_INIT};

// When the background last went in, and since when a character view has come without it (0: it has not); any thread
static uint64_t drew_ns, missed_ns, missed_since;
enum { RECENT_NS = 200000000, GIVE_UP_NS = 500000000 };   // the world's own tonemap still comes while the inventory opens

static int recent(const uint64_t *at, uint64_t now) {
    const uint64_t t = __atomic_load_n(at, __ATOMIC_RELAXED);
    return t && (now < t || now - t < RECENT_NS);
}

static void missed(const VkExecTarget *t) {
    if (t->height < 400) return;   // a small item preview
    const uint64_t now = plat_now_ns();
    if (!recent(&missed_ns, now) || recent(&drew_ns, now)) __atomic_store_n(&missed_since, now, __ATOMIC_RELAXED);
    static int told;
    if (!told && !recent(&drew_ns, now) && now >= __atomic_load_n(&missed_since, __ATOMIC_RELAXED) + GIVE_UP_NS) {
        char why[256];
        told = 1;
        vk_scene_figure_why(t->width, t->height, why, sizeof why);
        rt_log("vk: no inventory background, the default colors stay: %s", why);
    }
    __atomic_store_n(&missed_ns, now, __ATOMIC_RELAXED);
}

int inv_bg_state(void) {
    const uint64_t now = plat_now_ns(), since = __atomic_load_n(&missed_since, __ATOMIC_RELAXED);
    if (recent(&drew_ns, now)) return INV_BG_BEHIND;
    if (!recent(&missed_ns, now)) return INV_BG_COVER;
    return now < since + GIVE_UP_NS ? INV_BG_BEHIND : INV_BG_PLAIN;
}

void inv_bg_look(unsigned page_rgb, float veil, float fade) {
    plat_mutex_lock(&G.lock);
    G.page = page_rgb, G.veil = veil, G.fade = fade;
    plat_mutex_unlock(&G.lock);
}

void inv_bg_picture(unsigned char *rgba, int w, int h) {
    plat_mutex_lock(&G.lock);
    free(G.px);
    G.px = rgba, G.px_w = w, G.px_h = h, G.px_new = 1;
    plat_mutex_unlock(&G.lock);
}

static int init(VkCtx *c) {
    G.tried = 1;
    G.push = (PFN_vkCmdPushDescriptorSetKHR)vkGetDeviceProcAddr(c->device, "vkCmdPushDescriptorSetKHR");
    VkDescriptorSetLayoutBinding b[2];
    for (uint32_t i = 0; i < 2; i++)
        b[i] = (VkDescriptorSetLayoutBinding){.binding = i, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                              .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
    const VkDescriptorSetLayoutCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                                 .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR,
                                                 .bindingCount = 2, .pBindings = b};
    const VkPushConstantRange pr = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(Push)};
    const VkPipelineLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1,
                                           .pSetLayouts = &G.dsl, .pushConstantRangeCount = 1, .pPushConstantRanges = &pr};
    const VkSamplerCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR,
                                    .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                    .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE};
    G.ok = G.push && vkCreateDescriptorSetLayout(c->device, &dci, NULL, &G.dsl) == VK_SUCCESS &&
           vkCreatePipelineLayout(c->device, &li, NULL, &G.layout) == VK_SUCCESS && vkCreateSampler(c->device, &si, NULL, &G.samp) == VK_SUCCESS;
    if (!G.ok) rt_log("vk: no inventory background: its layout could not be created");
    return G.ok;
}

static VkPipeline pipe_for(VkCtx *c, VkFormat fmt) {
    size_t i = 0;
    const size_t n = sizeof G.pipe / sizeof G.pipe[0];
    while (i < n && G.pipe[i].fmt && G.pipe[i].fmt != fmt) i++;
    if (i == n) return VK_NULL_HANDLE;
    if (G.pipe[i].fmt) return G.pipe[i].p;   // a failed one is not tried again
    G.pipe[i].fmt = fmt;
    const VkShaderModuleCreateInfo mi[2] = {
        {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof msaa_fs_spv, .pCode = msaa_fs_spv},
        {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof inv_bg_spv, .pCode = inv_bg_spv}};
    VkShaderModule m[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    if (vkCreateShaderModule(c->device, &mi[0], NULL, &m[0]) == VK_SUCCESS && vkCreateShaderModule(c->device, &mi[1], NULL, &m[1]) == VK_SUCCESS) {
        const VkPipelineShaderStageCreateInfo st[2] = {
            {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = m[0], .pName = "main"},
            {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = m[1], .pName = "main"}};
        const VkPipelineVertexInputStateCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        const VkPipelineInputAssemblyStateCreateInfo ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                                                           .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
        const VkPipelineViewportStateCreateInfo vp = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        const VkPipelineRasterizationStateCreateInfo rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                                                           .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE, .lineWidth = 1.0f};
        const VkPipelineMultisampleStateCreateInfo ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                                                         .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
        const VkPipelineColorBlendAttachmentState ba = {   // color only: the picture's alpha stays as it is
            .blendEnable = VK_TRUE, .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA, .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
            .colorBlendOp = VK_BLEND_OP_ADD, .srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO, .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
            .alphaBlendOp = VK_BLEND_OP_ADD,
            .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT};
        const VkPipelineColorBlendStateCreateInfo bs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                                                        .attachmentCount = 1, .pAttachments = &ba};
        const VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT, VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT};
        const VkPipelineDynamicStateCreateInfo dy = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 2,
                                                     .pDynamicStates = dyn};
        const VkPipelineRenderingCreateInfo ri = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, .colorAttachmentCount = 1,
                                                  .pColorAttachmentFormats = &fmt};
        const VkGraphicsPipelineCreateInfo gi = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &ri, .stageCount = 2,
                                                 .pStages = st, .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pViewportState = &vp,
                                                 .pRasterizationState = &rs, .pMultisampleState = &ms, .pColorBlendState = &bs,
                                                 .pDynamicState = &dy, .layout = G.layout};
        if (vkCreateGraphicsPipelines(c->device, VK_NULL_HANDLE, 1, &gi, NULL, &G.pipe[i].p) != VK_SUCCESS) G.pipe[i].p = VK_NULL_HANDLE;
    }
    for (int k = 0; k < 2; k++) if (m[k]) vkDestroyShaderModule(c->device, m[k], NULL);
    if (!G.pipe[i].p) rt_log("vk: inventory background: no pipeline for format %d", (int)fmt);
    return G.pipe[i].p;
}

static void barrier(VkCommandBuffer cb, VkImage img, VkImageLayout from, VkPipelineStageFlags2 ss, VkAccessFlags2 sa, VkPipelineStageFlags2 ds,
                    VkAccessFlags2 da) {
    const VkImageMemoryBarrier2 b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2, .srcStageMask = ss, .srcAccessMask = sa, .dstStageMask = ds,
                                     .dstAccessMask = da, .oldLayout = from, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                                     .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = img,
                                     .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    vkCmdPipelineBarrier2(cb, &(VkDependencyInfo){.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &b});
}

// The pixels in hand into an image, recorded in cb. The old image goes once the GPU is past it.
static int upload(VkCtx *c, VkCommandBuffer cb) {
    static const unsigned char none[4];
    const unsigned char *px = G.px ? G.px : none;
    const uint32_t w = G.px ? (uint32_t)G.px_w : 1, h = G.px ? (uint32_t)G.px_h : 1;
    const VkDeviceSize bytes = (VkDeviceSize)w * h * 4;
    if (G.view) vk_defer_view(G.view);
    if (G.img) vk_defer_image(G.img, G.mem);
    G.img = VK_NULL_HANDLE, G.view = VK_NULL_HANDLE, G.has = 0, G.px_new = 0;
    const VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM,
                                  .extent = {w, h, 1}, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
                                  .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT};
    const VmaAllocationCreateInfo ia = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
    const VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = bytes, .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT};
    const VmaAllocationCreateInfo ba = {.usage = VMA_MEMORY_USAGE_AUTO,
                                        .flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT};
    VkBuffer buf = VK_NULL_HANDLE;
    VmaAllocation buf_mem = NULL;
    VmaAllocationInfo info = {0};
    int ok = vmaCreateBuffer(c->vma, &bi, &ba, &buf, &buf_mem, &info) == VK_SUCCESS && info.pMappedData &&
             vmaCreateImage(c->vma, &ii, &ia, &G.img, &G.mem, NULL) == VK_SUCCESS;
    if (ok) {
        const VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = G.img, .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                          .format = ii.format, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        ok = vkCreateImageView(c->device, &vi, NULL, &G.view) == VK_SUCCESS;
    }
    if (ok) {
        memcpy(info.pMappedData, px, bytes);
        vmaFlushAllocation(c->vma, buf_mem, 0, bytes);
        barrier(cb, G.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        const VkBufferImageCopy r = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = ii.extent};
        vkCmdCopyBufferToImage(cb, buf, G.img, VK_IMAGE_LAYOUT_GENERAL, 1, &r);
        barrier(cb, G.img, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        G.w = w, G.h = h, G.has = G.px != NULL;
    } else {
        G.view = VK_NULL_HANDLE;
        if (G.img) vmaDestroyImage(c->vma, G.img, G.mem), G.img = VK_NULL_HANDLE;
        rt_log("vk: inventory background: no room for a %ux%u picture", w, h);
    }
    if (buf) vk_defer_buffer(buf, buf_mem);
    free(G.px), G.px = NULL;
    return ok;
}

static int wanted(void) {
    if (!inv_armor_drawn() && !inv_items_drawn()) return 0;
    plat_mutex_lock(&G.lock);
    const int any = G.veil > 0 || G.has || G.px;
    plat_mutex_unlock(&G.lock);
    return any;
}

int vk_inv_bg_draw(VkExec *ex, VkFxDraw *d) {
    VkExecTarget z;
    if (!d->has_fs || !d->fs || !gfx_shader_is_tonemap(d->fs) || ex->pass_ncolor < 1 || !ex->color[0].img || !wanted()) return 0;
    if (vk_scene_figure_depth(ex->color[0].width, ex->color[0].height, &z)) return VK_FX_DRAW_PASS_END;
    missed(&ex->color[0]);
    return 0;
}

void vk_inv_bg_pass_end(VkExec *ex) {
    const VkExecTarget *t = &ex->color[0];
    VkExecTarget z;
    if (!t->image || t->level || t->base_layer || t->is3d || t->samples > 1 || !vk_scene_figure_depth(t->width, t->height, &z)) {
        missed(t);
        return;
    }
    const VkImageView zv = vk_exec_target_view(z.img, z.format, VK_IMAGE_VIEW_TYPE_2D, VK_IMAGE_ASPECT_DEPTH_BIT, z.level, z.base_layer, 1, 0);
    VkCtx *c = vk_ctx();
    plat_mutex_lock(&G.lock);
    if (!G.tried) init(c);
    const VkPipeline p = G.ok && zv ? pipe_for(c, t->format) : VK_NULL_HANDLE;
    // A view of its own, dropped once the GPU is past it: the target can be the color grade's stand-in
    const VkImageViewCreateInfo ti = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = t->image, .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                      .format = t->format, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    VkImageView tv = VK_NULL_HANDLE;
    if (!p || vkCreateImageView(c->device, &ti, NULL, &tv) != VK_SUCCESS) {
        plat_mutex_unlock(&G.lock);
        missed(t);
        return;
    }
    vk_exec_barrier(ex);
    const VkCommandBuffer cb = ex->cb;
    if (((G.px_new || !G.view) && !upload(c, cb)) || (!G.has && G.veil <= 0)) {
        vk_defer_view(tv);
        vk_exec_draw_new_cb(ex);
        plat_mutex_unlock(&G.lock);
        return;
    }
    const VkRenderingAttachmentInfo ca = {.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = tv, .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
                                          .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD, .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
    const VkRect2D all = {{0, 0}, {t->width, t->height}};
    const VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = all, .layerCount = 1, .colorAttachmentCount = 1,
                                .pColorAttachments = &ca};
    const VkViewport vp = {0.0f, 0.0f, (float)t->width, (float)t->height, 0.0f, 1.0f};
    vkCmdBeginRendering(cb, &ri);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
    vkCmdSetViewportWithCount(cb, 1, &vp);
    vkCmdSetScissorWithCount(cb, 1, &all);
    const VkDescriptorImageInfo di[2] = {{G.samp, zv, VK_IMAGE_LAYOUT_GENERAL}, {G.samp, G.view, VK_IMAGE_LAYOUT_GENERAL}};
    VkWriteDescriptorSet w[2];
    for (uint32_t i = 0; i < 2; i++)
        w[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = i, .descriptorCount = 1,
                                      .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &di[i]};
    rec_push(G.push, cb, VK_PIPELINE_BIND_POINT_GRAPHICS, G.layout, 0, 2, w);
    // The picture covers the screen; what overhangs is cut off evenly
    const float screen = (float)t->width / (float)t->height, shape = (float)G.w / (float)G.h;
    const float u = shape > screen ? screen / shape : 1.0f, v = shape > screen ? 1.0f : shape / screen;
    const Push pc = {.page = {(float)(G.page >> 16 & 255) / 255.0f, (float)(G.page >> 8 & 255) / 255.0f, (float)(G.page & 255) / 255.0f, G.veil},
                     .fit = {u, v, (1.0f - u) / 2.0f, (1.0f - v) / 2.0f}, .fade = G.fade, .has_picture = G.has,
                     .linear_out = t->format != VK_FORMAT_R8G8B8A8_UNORM && t->format != VK_FORMAT_B8G8R8A8_UNORM,   // the tonemap writes linear light into a float target
                     .cleared = 1.0f};
    vkCmdPushConstants(cb, G.layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
    vkCmdDraw(cb, 3, 1, 0, 0);
    vkCmdEndRendering(cb);
    barrier(cb, t->image, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
    vk_defer_view(tv);
    __atomic_store_n(&drew_ns, plat_now_ns(), __ATOMIC_RELAXED);
    ex->recorded += 10;
    vk_exec_draw_new_cb(ex);
    if (!G.logged) {
        G.logged = 1;
        rt_log("vk: inventory background over a %ux%u picture (format %d, depth %d)", t->width, t->height, (int)t->format, (int)z.format);
    }
    plat_mutex_unlock(&G.lock);
}

void vk_inv_bg_release(void) {
    VkCtx *c = vk_ctx();
    if (!c || !G.tried) return;
    plat_mutex_lock(&G.lock);
    if (G.view) vkDestroyImageView(c->device, G.view, NULL), G.view = VK_NULL_HANDLE;
    if (G.img) vmaDestroyImage(c->vma, G.img, G.mem), G.img = VK_NULL_HANDLE;
    for (size_t i = 0; i < sizeof G.pipe / sizeof G.pipe[0]; i++) if (G.pipe[i].p) vkDestroyPipeline(c->device, G.pipe[i].p, NULL);
    memset(G.pipe, 0, sizeof G.pipe);
    if (G.samp) vkDestroySampler(c->device, G.samp, NULL), G.samp = VK_NULL_HANDLE;
    if (G.layout) vkDestroyPipelineLayout(c->device, G.layout, NULL), G.layout = VK_NULL_HANDLE;
    if (G.dsl) vkDestroyDescriptorSetLayout(c->device, G.dsl, NULL), G.dsl = VK_NULL_HANDLE;
    G.tried = G.ok = G.has = 0;
    plat_mutex_unlock(&G.lock);
}
