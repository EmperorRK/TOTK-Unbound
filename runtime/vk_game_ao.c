// The game's own ambient occlusion (TOTK_GAME_AO, percent of it kept, 100 = as the game draws it, 0 = off; Lighting
// tab, next to XeGTAO).
//
// The game works out a screen-space occlusion of its own at a quarter of the scene's size (the blue channel of the
// first target of the one-draw quarter-size pass before the lighting pass, dithered). The half-size lighting pass
// copies it with a plain bilinear sample into the blue channel of its first target (lighting target 0, RGBA8), and the
// lighting composite multiplies the ambient light by 0.1 + 0.9 x that value on the surfaces whose material asks for it
// (docs/pipeline.md, "What the targets hold"). Worked out from a quarter-size depth, it smears across the edges of
// thin and far geometry at the resolutions this port draws, and its dither and sampling move with the camera: dark
// lines and flicker on far buildings (issue #435).
//
// Environment draws alone get a different view of lighting target 0. At 0 a component swizzle returns 1 for blue.
// In between, draw into a copy with blue = 1 - k + blue * k. The original stays intact for character lighting.
//
// The lighting pass uses the occlusion once more, for colour: it multiplies the saturation of the scenery's ambient
// light by 2 - min(clamp(blue * s), clamp(baked occlusion * t)), s being VK_C13_AO_COLOR of the environment block. Up
// to twice the saturation in an occluded corner is a yellow shade once the darkness over it is gone. The pass covers
// characters too, whose blue has to stay, so not the blue but s changes: s / k reaches 1 the sooner the less occlusion
// is kept, and at 0 everywhere. Only the lighting shaders of scenery read s, and the characters' ambient light is
// their composite's own.
#include "vk_game_ao.h"

#include <string.h>

#include "cfg.h"
#include "game_ao_spv.h"
#include "host.h"
#include "msaa_fs_spv.h"
#include "nvn_api.h"
#include "platform/platform.h"
#include "vk_cfx.h"
#include "vk_exec.h"
#include "vk_matlayer.h"
#include "vk_pass.h"
#include "vk_views.h"

// The setting, read once per config change: the percent of the game's occlusion that stays
static struct {
    unsigned seen;
    int pct;
} C = {.seen = ~0u, .pct = 100};

static int pct_now(void) {
    unsigned v = cfg_version();
    if (__atomic_load_n(&C.seen, __ATOMIC_ACQUIRE) != v) {
        double p = cfg_double("TOTK_GAME_AO");
        __atomic_store_n(&C.pct, p < 0.0 ? 0 : p > 100.0 ? 100 : (int)(p + 0.5), __ATOMIC_RELAXED);
        __atomic_store_n(&C.seen, v, __ATOMIC_RELEASE);
    }
    return __atomic_load_n(&C.pct, __ATOMIC_RELAXED);
}

int vk_game_ao_wanted(void) { return pct_now() < 100; }

// TOTK_GAME_AO_AB=1 with TOTK_AB: the B blocks keep the game's occlusion, to compare in one run
static int ab_on(void) {
    static int ab = -1;
    if (ab < 0) {
        const char *e = cfg_get("TOTK_GAME_AO_AB");
        ab = e && *e == '1';
    }
    return ab;
}

float vk_game_ao_color_scale(void) {
    int pct = pct_now();
    if (pct >= 100 || (ab_on() && rt_ab())) return 1.0f;
    return 100.0f / (pct ? (float)pct : 0.1f);   // at 0 no less than 1 from the darkest blue the game makes
}

// ---- Planning: the lighting pass's target, then the composite that reads it

static struct {
    VkExecTarget scene, lit;  // the scene colour of the last G-buffer pass, and of the last lighting pass
    VkExecTarget ao;          // lighting target 0
    uint64_t frame;           // of ao; 0: none, or applied already
} S;

static uint64_t frame_now(void) { return __atomic_load_n(&gfx_counters.frames, __ATOMIC_RELAXED) + 1; }

int vk_game_ao_plan(const VkExec *ex, int pass, VkExecJob *j) {
    if (!pass || !vk_game_ao_wanted()) return 0;
    VkPassGbuf g;
    if (vk_pass_gbuffer(ex, &g) && g.scene) {
        S.scene = *g.scene;
        return 0;
    }
    if (S.scene.image && vk_pass_is_lighting(ex, &S.scene)) {
        // A second lighting pass of the frame (water, or more G-buffer after the first) writes the target again:
        // the composite after it is the one to change
        const VkExecTarget *t = &ex->color[0];
        int ok = t->image && t->img && !t->level && t->samples == 1 && t->format == VK_FORMAT_R8G8B8A8_UNORM;
        S.ao = ok ? *t : (VkExecTarget){0};
        // Half-size passes with three targets and a D32F depth follow the lighting (the game's lamps) and read as
        // G-buffer passes: the composite is matched against the scene of the lighting pass
        S.lit = S.scene;
        S.frame = ok ? frame_now() : 0;
        return 0;
    }
    if (!S.frame || !vk_pass_is_composite(ex, &S.lit)) return 0;
    // Once per lighting pass: the composites that follow without one (a night frame has many, one per batch of
    // lamps) reuse the same copy. An image of an earlier frame may be freed.
    int now = S.frame == frame_now();
    S.frame = 0;
    if (!now) return 0;
    memset(j, 0, sizeof *j);
    j->kind = VK_JOB_GAME_AO;
    j->sun = S.ao;
    // The composite's own targets, which a chunked replay resolves the job by (vk_pass.c vk_fx_revive)
    j->scene = ex->color[0], j->depth = ex->depth;
    return 1;
}

// ---- The pass

static struct {
    PlatMutex lock;
    int failed, logged;
    VkFormat fmt;
    VkPipelineLayout layout;
    VkPipeline pipe;
    VkCfxImg copy;
} G = {.lock = PLAT_MUTEX_INIT};

// Published under the texture lock, which the descriptor lookup holds too.
static struct {
    VkImage source, image;
    VkImageView view;
    uint64_t frame;
} binding;

static void publish_locked(VkImage source, VkImage image, VkImageView view) {
    if (binding.view != view || binding.image != image) vk_texture_own_changed();
    binding.source = source;
    binding.image = image;
    binding.view = view;
    __atomic_store_n(&binding.frame, view ? frame_now() : 0, __ATOMIC_RELEASE);
}

static int make_pipe(VkCtx *c, VkFormat fmt) {
    if (!G.layout) {
        VkPushConstantRange pr = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, 4};
        VkPipelineLayoutCreateInfo pl = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                         .pushConstantRangeCount = 1, .pPushConstantRanges = &pr};
        if (vkCreatePipelineLayout(c->device, &pl, NULL, &G.layout) != VK_SUCCESS) return G.layout = VK_NULL_HANDLE, 0;
    }
    VkShaderModuleCreateInfo vmi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                    .codeSize = sizeof msaa_fs_spv, .pCode = msaa_fs_spv};
    VkShaderModuleCreateInfo fmi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                    .codeSize = sizeof game_ao_spv, .pCode = game_ao_spv};
    VkShaderModule vm = VK_NULL_HANDLE, fm = VK_NULL_HANDLE;
    if (vkCreateShaderModule(c->device, &vmi, NULL, &vm) != VK_SUCCESS ||
        vkCreateShaderModule(c->device, &fmi, NULL, &fm) != VK_SUCCESS) {
        if (vm) vkDestroyShaderModule(c->device, vm, NULL);
        return 0;
    }
    VkPipelineShaderStageCreateInfo st[2] = {
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT,
         .module = vm, .pName = "main"},
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
         .module = fm, .pName = "main"}};
    // Blue only: new = source + old * (1 - source alpha), game_ao.frag
    VkPipelineColorBlendAttachmentState cba = {
        .blendEnable = VK_TRUE,
        .srcColorBlendFactor = VK_BLEND_FACTOR_ONE, .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .colorBlendOp = VK_BLEND_OP_ADD,
        .srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO, .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
        .alphaBlendOp = VK_BLEND_OP_ADD,
        .colorWriteMask = VK_COLOR_COMPONENT_B_BIT};
    VkPipelineVertexInputStateCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                                                 .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    VkPipelineViewportStateCreateInfo vp = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    VkPipelineRasterizationStateCreateInfo rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                                                 .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE,
                                                 .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1.0f};
    VkPipelineMultisampleStateCreateInfo ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                                               .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
    VkPipelineColorBlendStateCreateInfo cbs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                                               .attachmentCount = 1, .pAttachments = &cba};
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT, VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT};
    VkPipelineDynamicStateCreateInfo dy = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                                           .dynamicStateCount = 2, .pDynamicStates = dyn};
    VkPipelineRenderingCreateInfo ri = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
                                        .colorAttachmentCount = 1, .pColorAttachmentFormats = &fmt};
    VkGraphicsPipelineCreateInfo gi = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &ri,
                                       .stageCount = 2, .pStages = st, .pVertexInputState = &vi,
                                       .pInputAssemblyState = &ia, .pViewportState = &vp, .pRasterizationState = &rs,
                                       .pMultisampleState = &ms, .pColorBlendState = &cbs, .pDynamicState = &dy,
                                       .layout = G.layout};
    if (G.pipe) vkDestroyPipeline(c->device, G.pipe, NULL), G.pipe = VK_NULL_HANDLE;
    VkResult r = vkCreateGraphicsPipelines(c->device, VK_NULL_HANDLE, 1, &gi, NULL, &G.pipe);
    vkDestroyShaderModule(c->device, vm, NULL);
    vkDestroyShaderModule(c->device, fm, NULL);
    if (r != VK_SUCCESS) return G.pipe = VK_NULL_HANDLE, 0;
    G.fmt = fmt;
    return 1;
}

static void mem_barrier(VkCommandBuffer cb, VkPipelineStageFlags2 ss, VkAccessFlags2 sa, VkPipelineStageFlags2 ds,
                        VkAccessFlags2 da) {
    VkMemoryBarrier2 mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, .srcStageMask = ss, .srcAccessMask = sa,
                           .dstStageMask = ds, .dstAccessMask = da};
    VkDependencyInfo d = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &mb};
    vkCmdPipelineBarrier2(cb, &d);
}

void vk_game_ao_exec(VkExec *ex, const VkExecJob *j) {
    const VkExecTarget *t = &j->sun;
    VkCtx *c = vk_ctx();
    int pct = pct_now();
    if (!c || !t->img || !t->image || pct >= 100) {
        __atomic_store_n(&binding.frame, 0, __ATOMIC_RELEASE);
        return;
    }
    if (ab_on() && rt_ab()) {
        __atomic_store_n(&binding.frame, 0, __ATOMIC_RELEASE);
        return;
    }
    // TOTK_GAME_AO_DEBUG=1 forces full occlusion to show where the environment uses it.
    static int dbg = -1;
    if (dbg < 0) {
        const char *e = cfg_get("TOTK_GAME_AO_DEBUG");
        dbg = e && *e == '1';
    }
    // A constant blue needs neither a copy nor a draw. Keep the same sampler and all other channels.
    if (!pct && !dbg) {
        VkvSpec spec = {.format = t->format, .type = VK_IMAGE_VIEW_TYPE_2D, .aspect = VK_IMAGE_ASPECT_COLOR_BIT,
                        .level = t->level, .levels = 1, .layer = t->base_layer, .layers = 1,
                        .swizzle = {NVN_TEXTURE_SWIZZLE_R, NVN_TEXTURE_SWIZZLE_G,
                                    NVN_TEXTURE_SWIZZLE_ONE, NVN_TEXTURE_SWIZZLE_A}};
        vk_texture_lock();
        VkImageView view = vkv_view(t->img, &spec);
        publish_locked(t->image, t->image, view);
        vk_texture_unlock();
        return;
    }
    float keep = dbg ? -1.0f : (float)pct / 100.0f;
    plat_mutex_lock(&G.lock);
    int ok = !G.failed && (G.pipe && G.fmt == t->format ? 1 : make_pipe(c, t->format));
    if (!ok && !G.failed) {
        G.failed = 1;
        rt_log("vk_game_ao: the pass could not be made (format %d): the game's own ambient occlusion stays",
               (int)t->format);
    }
    vk_cfx_lock();
    G.copy.attachment = 1;
    ok = ok && vk_cfx_image(&G.copy, t->width, t->height, t->format, NULL);
    vk_cfx_unlock();
    if (!ok) {
        __atomic_store_n(&binding.frame, 0, __ATOMIC_RELEASE);
    } else {
        vk_exec_barrier(ex);   // a target in the feedback layout goes back to GENERAL
        VkCommandBuffer cb = ex->cb;
        const VkPipelineStageFlags2 CA = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        const VkPipelineStageFlags2 CP = VK_PIPELINE_STAGE_2_COPY_BIT;
        VkImageCopy r = {.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, t->level, t->base_layer, 1},
                         .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .extent = {t->width, t->height, 1}};
        // Wait for the lighting writes and for any earlier composite to finish reading the copy.
        mem_barrier(cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT, CP,
                    VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT);
        vkCmdCopyImage(cb, t->image, VK_IMAGE_LAYOUT_GENERAL, G.copy.img, VK_IMAGE_LAYOUT_GENERAL, 1, &r);
        mem_barrier(cb, CP, VK_ACCESS_2_TRANSFER_WRITE_BIT, CA,
                    VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        VkRenderingAttachmentInfo ca = {.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = G.copy.view,
                                        .imageLayout = VK_IMAGE_LAYOUT_GENERAL, .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD,
                                        .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
        VkRenderingInfo ri = {.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = {{0, 0}, {t->width, t->height}},
                              .layerCount = 1, .colorAttachmentCount = 1, .pColorAttachments = &ca};
        vkCmdBeginRendering(cb, &ri);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, G.pipe);
        VkViewport vp = {0.0f, 0.0f, (float)t->width, (float)t->height, 0.0f, 1.0f};
        VkRect2D sc = {{0, 0}, {t->width, t->height}};
        vkCmdSetViewportWithCount(cb, 1, &vp);
        vkCmdSetScissorWithCount(cb, 1, &sc);
        vkCmdPushConstants(cb, G.layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof keep, &keep);
        vkCmdDraw(cb, 3, 1, 0, 0);
        vkCmdEndRendering(cb);
        mem_barrier(cb, CA, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT |
                        VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        ex->recorded += 10;
        vk_exec_draw_new_cb(ex);   // our pipeline's fixed state replaced what the game's draws had set
        vk_texture_lock();
        publish_locked(t->image, G.copy.img, G.copy.view);
        vk_texture_unlock();
        if (!G.logged) {
            G.logged = 1;
            rt_log("vk_game_ao: the game's own ambient occlusion at %d %% (lighting target 0, %ux%u%s)", pct,
                   t->width, t->height, ab_on() ? ", A/B: B keeps it" : "");
        }
    }
    plat_mutex_unlock(&G.lock);
}

// Both families read lighting target 0 at handle 0x28. Only the character shaders also bind
// the environment mask (0x1e). Their cel shading uses the original blue for self-shadowing (#499).
int vk_game_ao_draw(VkExec *ex, VkFxDraw *d) {
    if (ex->pass_ncolor != 1 || ex->depth.format != VK_FORMAT_D16_UNORM || !d->has_fs || !d->fs) return 0;
    if (__atomic_load_n(&binding.frame, __ATOMIC_ACQUIRE) != frame_now() ||
        !vk_pass_composite_textures(d->fs, 0)) return 0;
    enum { LIGHT_SLOT = 16 };   // fragment handle 0x28, as in vk_hwrt.c vk_hwrt_char_draw
    uint64_t h = ex->tex[1][LIGHT_SLOT];
    if (!h) return 0;
    vk_texture_lock();
    const VkTexImage *img = vk_texture_by_id_locked((int)(h & 0xfffff), NULL, NULL);
    int same = img && img->image == binding.source;
    vk_texture_unlock();
    if (same) {
        d->texture_slot3 = LIGHT_SLOT;
        d->texture3 = (h & ~0xfffffull) | VK_MATL_AO_ID;
    }
    return 0;
}

int vk_game_ao_view(VkImageView *view, VkImage *image) {
    *view = binding.view;
    *image = binding.image;
    return *view != VK_NULL_HANDLE;
}

void vk_game_ao_release(void) {
    VkCtx *c = vk_ctx();
    plat_mutex_lock(&G.lock);
    memset(&binding, 0, sizeof binding);
    if (c) vk_cfx_image_free(&G.copy);
    if (c && G.pipe) vkDestroyPipeline(c->device, G.pipe, NULL);
    if (c && G.layout) vkDestroyPipelineLayout(c->device, G.layout, NULL);
    G.pipe = VK_NULL_HANDLE, G.layout = VK_NULL_HANDLE, G.failed = 0, G.logged = 0;
    plat_mutex_unlock(&G.lock);
    memset(&S, 0, sizeof S);
}
