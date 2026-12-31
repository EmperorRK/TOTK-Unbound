// Fog of war on the Purah Pad's map: the shading (map_fog.c says what is shaded and where the map is).
//
// The game draws the map's tiles into a picture of its own, RGB10A2 without depth, 2250 x 1080 of the interface's layout
// units (1500x720 at a 1280x720 output), and then lays the middle of that picture over the screen and puts the icons,
// names and its frame on top (frame dump of 1.2.1, 2026-12-31). So the shade goes over the tiles once that pass has ended
// and dims none of the icons.
#include "vk_map_fog.h"

#include <math.h>
#include <string.h>

#include "coop_core.h"
#include "gfx.h"
#include "host.h"
#include "map_fog.h"
#include "map_fog_spv.h"
#include "msaa_fs_spv.h"
#include "platform/platform.h"
#include "vk.h"
#include "vk_exec.h"
#include "vk_memory.h"
#include "vk_prof.h"
#include "vk_transient.h"

#define LAYOUT_W 2250.f   // the tiles' picture, in layout units
#define LAYOUT_H 1080.f

static struct {
    PlatMutex lock;
    int tried, ok, logged;
    PFN_vkCmdPushDescriptorSetKHR push;
    VkDescriptorSetLayout dsl;
    VkPipelineLayout layout;
    struct { VkFormat fmt; VkPipeline p; } pipe[4];
    VkSampler samp;
    VkImage img;   // the visited picture of the layer shown
    VmaAllocation mem;
    VkImageView view;
    int layer, stale;                        // the layer in img, -1 none; 1: seen has changed since
    uint32_t changes;                        // of seen
    uint8_t seen[FOG_LAYERS][FOG_H][FOG_W];
    FogPlace place;          // where the tiles are drawn
    uint32_t pass;           // the pass whose tiles place was last taken from
    uint64_t placed_ms;
    float scale;             // layout units per metre, by the tiles
} G = {.lock = PLAT_MUTEX_INIT};

static void img_barrier(VkCommandBuffer cb, VkImage img, VkImageLayout old_l, VkPipelineStageFlags2 ss, VkAccessFlags2 sa,
                        VkPipelineStageFlags2 ds, VkAccessFlags2 da) {
    VkImageMemoryBarrier2 b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2, .srcStageMask = ss, .srcAccessMask = sa,
                               .dstStageMask = ds, .dstAccessMask = da, .oldLayout = old_l,
                               .newLayout = VK_IMAGE_LAYOUT_GENERAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                               .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = img,
                               .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    VkDependencyInfo d = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1,
                          .pImageMemoryBarriers = &b};
    vkCmdPipelineBarrier2(cb, &d);
}

static VkImageView view_of(VkCtx *c, VkImage img, VkFormat fmt) {
    VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = img,
                                .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = fmt,
                                .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    VkImageView v = VK_NULL_HANDLE;
    return vkCreateImageView(c->device, &vi, NULL, &v) == VK_SUCCESS ? v : VK_NULL_HANDLE;
}

static int init(VkCtx *c) {
    G.tried = 1, G.layer = -1;
    G.push = (PFN_vkCmdPushDescriptorSetKHR)vkGetDeviceProcAddr(c->device, "vkCmdPushDescriptorSetKHR");
    VkDescriptorSetLayoutBinding b = {.binding = 0, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
                                      .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER};
    VkDescriptorSetLayoutCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                           .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR,
                                           .bindingCount = 1, .pBindings = &b};
    VkPushConstantRange pr = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, 32};
    VkPipelineLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1,
                                     .pSetLayouts = &G.dsl, .pushConstantRangeCount = 1, .pPushConstantRanges = &pr};
    VkSamplerCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_LINEAR,
                              .minFilter = VK_FILTER_LINEAR, .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                              .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                              .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .maxLod = 0};
    VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
                            .format = VK_FORMAT_R8_UNORM, .extent = {FOG_W, FOG_H, 1}, .mipLevels = 1, .arrayLayers = 1,
                            .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
                            .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT};
    VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
    G.ok = G.push && vkCreateDescriptorSetLayout(c->device, &dci, NULL, &G.dsl) == VK_SUCCESS &&
           vkCreatePipelineLayout(c->device, &li, NULL, &G.layout) == VK_SUCCESS &&
           vkCreateSampler(c->device, &si, NULL, &G.samp) == VK_SUCCESS &&
           vmaCreateImage(c->vma, &ii, &ai, &G.img, &G.mem, NULL) == VK_SUCCESS &&
           (G.view = view_of(c, G.img, VK_FORMAT_R8_UNORM)) != VK_NULL_HANDLE;
    if (!G.ok) rt_log("vk: map fog off: its picture could not be created");
    return G.ok;
}

static VkPipeline pipe_for(VkCtx *c, VkFormat fmt) {
    size_t i = 0, n = sizeof G.pipe / sizeof G.pipe[0];
    while (i < n && G.pipe[i].p && G.pipe[i].fmt != fmt) i++;
    if (i == n) return VK_NULL_HANDLE;
    if (G.pipe[i].p || G.pipe[i].fmt == fmt) return G.pipe[i].p;   // a failed one is not tried again
    G.pipe[i].fmt = fmt;
    VkShaderModuleCreateInfo vmi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof msaa_fs_spv,
                                    .pCode = msaa_fs_spv};
    VkShaderModuleCreateInfo fmi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof map_fog_spv,
                                    .pCode = map_fog_spv};
    VkShaderModule vm = VK_NULL_HANDLE, fm = VK_NULL_HANDLE;
    if (vkCreateShaderModule(c->device, &vmi, NULL, &vm) == VK_SUCCESS &&
        vkCreateShaderModule(c->device, &fmi, NULL, &fm) == VK_SUCCESS) {
        VkPipelineShaderStageCreateInfo st[2] = {
            {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT,
             .module = vm, .pName = "main"},
            {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
             .module = fm, .pName = "main"}};
        VkPipelineVertexInputStateCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                                                     .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
        VkPipelineViewportStateCreateInfo vp = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        VkPipelineRasterizationStateCreateInfo rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                                                     .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE,
                                                     .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1.0f};
        VkPipelineMultisampleStateCreateInfo ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                                                   .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
        // colour only: the alpha of the picture stays as it is
        VkPipelineColorBlendAttachmentState ba = {
            .blendEnable = VK_TRUE, .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA,
            .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, .colorBlendOp = VK_BLEND_OP_ADD,
            .srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO, .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
            .alphaBlendOp = VK_BLEND_OP_ADD,
            .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT};
        VkPipelineColorBlendStateCreateInfo bs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                                                  .attachmentCount = 1, .pAttachments = &ba};
        VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT, VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT};
        VkPipelineDynamicStateCreateInfo dy = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                                               .dynamicStateCount = 2, .pDynamicStates = dyn};
        VkPipelineRenderingCreateInfo ri = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
                                            .colorAttachmentCount = 1, .pColorAttachmentFormats = &fmt};
        VkGraphicsPipelineCreateInfo gi = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &ri,
                                           .stageCount = 2, .pStages = st, .pVertexInputState = &vi,
                                           .pInputAssemblyState = &ia, .pViewportState = &vp, .pRasterizationState = &rs,
                                           .pMultisampleState = &ms, .pColorBlendState = &bs, .pDynamicState = &dy,
                                           .layout = G.layout};
        if (vkCreateGraphicsPipelines(c->device, VK_NULL_HANDLE, 1, &gi, NULL, &G.pipe[i].p) != VK_SUCCESS)
            G.pipe[i].p = VK_NULL_HANDLE;
    }
    if (vm) vkDestroyShaderModule(c->device, vm, NULL);
    if (fm) vkDestroyShaderModule(c->device, fm, NULL);
    if (!G.pipe[i].p) rt_log("vk: map fog: no pipeline for format %d", (int)fmt);
    return G.pipe[i].p;
}

// Brings img up to the layer shown and to what the player has seen by now.
static void upload(VkExec *ex, int layer) {
    if (map_fog_picture(&G.changes, G.seen)) G.stale = 1;
    if (!G.stale && G.layer == layer) return;
    VkBuffer from;
    VkDeviceSize at;
    memcpy(vkt_alloc(vk_exec_transient(ex), sizeof G.seen[0], &from, &at), G.seen[layer], sizeof G.seen[0]);
    const VkPipelineStageFlags2 XF = VK_PIPELINE_STAGE_2_TRANSFER_BIT, FS = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    img_barrier(ex->cb, G.img, VK_IMAGE_LAYOUT_UNDEFINED, FS, 0, XF, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    VkBufferImageCopy bc = {.bufferOffset = at, .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                            .imageExtent = {FOG_W, FOG_H, 1}};
    vkCmdCopyBufferToImage(ex->cb, from, G.img, VK_IMAGE_LAYOUT_GENERAL, 1, &bc);
    img_barrier(ex->cb, G.img, VK_IMAGE_LAYOUT_GENERAL, XF, VK_ACCESS_2_TRANSFER_WRITE_BIT, FS, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    ex->recorded += 3;
    G.layer = layer, G.stale = 0;
}

static int is_tiles(const VkExec *ex) {
    const VkExecTarget *t = &ex->color[0];
    return ex->pass_ncolor == 1 && t->image && !ex->depth.image && t->format == VK_FORMAT_A2B10G10R10_UNORM_PACK32 &&
           !t->level && !t->base_layer && !t->is3d && t->samples <= 1 && t->height >= 540 &&
           fabsf((float)t->width / (float)t->height - LAYOUT_W / LAYOUT_H) < 0.01f;
}

// Takes the map's place from the first tile of a pass. A tile's vertex uniforms at slot 0 hold, from float 16, the rows
// (s 0 0 x) and (0 s 0 y): its middle in layout units and its size, 1000 m at 300 units (frame dump of 1.2.1).
static void take_place(const VkExec *ex) {
    const p_bind_buf *u = &ex->ubo[0][0];
    float f[24];
    VkMemSpan sp;
    MapFogView v;
    if (G.pass == ex->pass_serial || !u->addr || u->size < sizeof f || !map_fog_view(&v)) return;
    if (!vk_exec_upd_read(ex, u->addr, f, sizeof f)) {   // not changed by the commands before this draw: as in memory
        if (!vk_mem_resolve(u->addr, sizeof f, &sp)) return;
        memcpy(f, (const void *)(uintptr_t)u->addr, sizeof f);
    }
    float s = f[16];
    // the picture's backdrop is drawn with the same shaders at size 1
    if (!(s > 0.01f && s < 10.f) || s == 1.f || f[21] != s || f[17] || f[18] || f[20] || !isfinite(f[19]) || !isfinite(f[23])) return;
    plat_mutex_lock(&G.lock);
    uint64_t now = plat_now_ms();
    if (now - G.placed_ms > 500) G.place.have = 0;   // the map was closed in between
    G.pass = ex->pass_serial, G.placed_ms = now, G.scale = 3.f * s;
    fog_place_step(&G.place, f[19], f[23], G.scale, v.cx, v.cz);
    plat_mutex_unlock(&G.lock);
}

int vk_map_fog_draw(VkExec *ex, VkFxDraw *d) {
    (void)d;
    if (!map_fog_live() || !is_tiles(ex)) return 0;
    take_place(ex);
    return VK_FX_DRAW_PASS_END;
}

void vk_map_fog_pass_end(VkExec *ex) {
    const VkExecTarget *t = &ex->color[0];
    MapFogView v;
    if (!is_tiles(ex) || !map_fog_view(&v)) return;
    VkCtx *c = vk_ctx();
    plat_mutex_lock(&G.lock);
    if (!G.tried) init(c);
    if (G.pass == ex->pass_serial) v.cx = G.place.cx, v.cz = G.place.cz, v.scale = G.scale;
    VkPipeline p = G.ok ? pipe_for(c, t->format) : VK_NULL_HANDLE;
    VkImageView tv = p ? view_of(c, t->image, t->format) : VK_NULL_HANDLE;   // dropped once the GPU is past it
    if (!tv) {
        plat_mutex_unlock(&G.lock);
        return;
    }
    vk_exec_barrier(ex);
    VkCommandBuffer cb = ex->cb;
    const VkPipelineStageFlags2 ALL = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, OUT = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkProfSpan span = vk_prof_begin(cb, PROF_MAP_FOG);
    upload(ex, v.layer);
    img_barrier(cb, t->image, VK_IMAGE_LAYOUT_GENERAL, ALL, VK_ACCESS_2_MEMORY_WRITE_BIT, OUT,
                VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    VkRenderingAttachmentInfo ca = {.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = tv,
                                    .imageLayout = VK_IMAGE_LAYOUT_GENERAL, .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD,
                                    .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
    VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = {{0, 0}, {t->width, t->height}},
                          .layerCount = 1, .colorAttachmentCount = 1, .pColorAttachments = &ca};
    vkCmdBeginRendering(cb, &ri);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
    VkViewport vp = {0.0f, 0.0f, (float)t->width, (float)t->height, 0.0f, 1.0f};
    VkRect2D sc = {{0, 0}, {t->width, t->height}};
    vkCmdSetViewportWithCount(cb, 1, &vp);
    vkCmdSetScissorWithCount(cb, 1, &sc);
    VkDescriptorImageInfo ii = {G.samp, G.view, VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet w = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = 0, .descriptorCount = 1,
                              .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &ii};
    rec_push(G.push, cb, VK_PIPELINE_BIND_POINT_GRAPHICS, G.layout, 0, 1, &w);
    float pc[8] = {v.cx, v.cz, LAYOUT_H / ((float)t->height * v.scale), v.strength, (float)t->width / 2,
                   (float)t->height / 2, 1.f / (FOG_W * FOG_CELL), 1.f / (FOG_H * FOG_CELL)};
    vkCmdPushConstants(cb, G.layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, pc);
    vkCmdDraw(cb, 3, 1, 0, 0);
    vkCmdEndRendering(cb);
    vk_prof_end(cb, &span, 1);
    img_barrier(cb, t->image, VK_IMAGE_LAYOUT_GENERAL, OUT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, ALL,
                VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
    vk_defer_view(tv);
    ex->recorded += 11;
    vk_exec_draw_new_cb(ex);
    if (!G.logged) G.logged = 1, rt_log("vk: map fog over the %ux%u map picture", t->width, t->height);
    plat_mutex_unlock(&G.lock);
}

void vk_map_fog_release(void) {
    VkCtx *c = vk_ctx();
    if (!c || !G.tried) return;
    plat_mutex_lock(&G.lock);
    if (G.view) vkDestroyImageView(c->device, G.view, NULL), G.view = VK_NULL_HANDLE;
    if (G.img) vmaDestroyImage(c->vma, G.img, G.mem), G.img = VK_NULL_HANDLE;
    for (size_t i = 0; i < sizeof G.pipe / sizeof G.pipe[0]; i++)
        if (G.pipe[i].p) vkDestroyPipeline(c->device, G.pipe[i].p, NULL);
    memset(G.pipe, 0, sizeof G.pipe);
    if (G.samp) vkDestroySampler(c->device, G.samp, NULL), G.samp = VK_NULL_HANDLE;
    if (G.layout) vkDestroyPipelineLayout(c->device, G.layout, NULL), G.layout = VK_NULL_HANDLE;
    if (G.dsl) vkDestroyDescriptorSetLayout(c->device, G.dsl, NULL), G.dsl = VK_NULL_HANDLE;
    G.tried = G.ok = 0;
    plat_mutex_unlock(&G.lock);
}
