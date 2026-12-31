// Smooth Distance Fade-In (TOTK_DISTANCE_FADE).
// Runs in VK_JOB_SCENE_FX right after lighting composite: tracks previous-frame depth and colour
// via camera reprojection and fades newly appearing distant static scenery objects in over ~1 s.
#include "vk_distfade.h"

#include <math.h>
#include <string.h>

#include "cfg.h"
#include "dist_fade_spv.h"
#include "host.h"
#include "platform/platform.h"
#include "vk_exec.h"
#include "vk_prof.h"
#include "vk_scene.h"

typedef struct {
    int enabled;
    int debug;
} FadeSnap;

static struct {
    unsigned seen;
    int cur;
    FadeSnap snap[2];
    PlatMutex lock;
} P = {.seen = ~0u, .lock = PLAT_MUTEX_INIT};

static FadeSnap read_snap(void) {
    unsigned v = cfg_version();
    if (__atomic_load_n(&P.seen, __ATOMIC_ACQUIRE) != v) {
        plat_mutex_lock(&P.lock);
        if (P.seen != v) {
            FadeSnap *s = &P.snap[!P.cur];
            s->enabled = cfg_bool("TOTK_DISTANCE_FADE");
            s->debug = cfg_bool("TOTK_DISTANCE_FADE_DEBUG");
            __atomic_store_n(&P.cur, !P.cur, __ATOMIC_RELEASE);
            __atomic_store_n(&P.seen, v, __ATOMIC_RELEASE);
        }
        plat_mutex_unlock(&P.lock);
    }
    return P.snap[__atomic_load_n(&P.cur, __ATOMIC_ACQUIRE)];
}

int vk_distfade_wanted(void) {
    return read_snap().enabled != 0;
}

typedef struct {
    VkImage img;
    VmaAllocation alloc;
    VkImageView view;
} FadeImg;

static struct {
    PlatMutex lock;
    int tried, ok, logged;
    PFN_vkCmdPushDescriptorSetKHR push;
    VkDescriptorSetLayout dsl;
    VkPipelineLayout layout;
    VkPipeline pipe;
    VkSampler near_samp, lin_samp;
    FadeImg depth[2], scene[2], state[2];
    uint32_t w, h;
    int ping;
    int has_hist;
    uint64_t last_ns;
} G = {.lock = PLAT_MUTEX_INIT};

static void img_barrier(VkCommandBuffer cb, VkImage img, VkImageLayout old_l, VkImageLayout new_l,
                        VkPipelineStageFlags2 ss, VkAccessFlags2 sa, VkPipelineStageFlags2 ds, VkAccessFlags2 da) {
    VkImageMemoryBarrier2 b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                               .srcStageMask = ss, .srcAccessMask = sa,
                               .dstStageMask = ds, .dstAccessMask = da,
                               .oldLayout = old_l, .newLayout = new_l,
                               .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                               .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                               .image = img,
                               .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    VkDependencyInfo di = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &b};
    vkCmdPipelineBarrier2(cb, &di);
}

static int init_distfade(VkCtx *c) {
    G.tried = 1;
    G.push = (PFN_vkCmdPushDescriptorSetKHR)vkGetDeviceProcAddr(c->device, "vkCmdPushDescriptorSetKHR");
    VkDescriptorSetLayoutBinding b[9] = {
        {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,          .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT},
        {.binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT},
        {.binding = 2, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT},
        {.binding = 3, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT},
        {.binding = 4, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT},
        {.binding = 5, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT},
        {.binding = 6, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,          .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT},
        {.binding = 7, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,          .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT},
        {.binding = 8, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,          .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT},
    };
    VkDescriptorSetLayoutCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                           .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR,
                                           .bindingCount = 9, .pBindings = b};
    VkPushConstantRange pr = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 112};
    VkPipelineLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                     .setLayoutCount = 1, .pSetLayouts = &G.dsl,
                                     .pushConstantRangeCount = 1, .pPushConstantRanges = &pr};
    VkSamplerCreateInfo ns = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                              .magFilter = VK_FILTER_NEAREST, .minFilter = VK_FILTER_NEAREST,
                              .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
                              .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                              .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                              .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .maxLod = 0.0f};
    VkSamplerCreateInfo ls = ns;
    ls.magFilter = VK_FILTER_LINEAR;
    ls.minFilter = VK_FILTER_LINEAR;
    VkShaderModuleCreateInfo mi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                   .codeSize = sizeof dist_fade_spv, .pCode = dist_fade_spv};
    VkShaderModule m = VK_NULL_HANDLE;
    if (!G.push || vkCreateDescriptorSetLayout(c->device, &dci, NULL, &G.dsl) != VK_SUCCESS ||
        vkCreatePipelineLayout(c->device, &li, NULL, &G.layout) != VK_SUCCESS ||
        vkCreateSampler(c->device, &ns, NULL, &G.near_samp) != VK_SUCCESS ||
        vkCreateSampler(c->device, &ls, NULL, &G.lin_samp) != VK_SUCCESS ||
        vkCreateShaderModule(c->device, &mi, NULL, &m) != VK_SUCCESS) {
        rt_log("vk_distfade: init failed");
        return 0;
    }
    VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
                                      .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = m, .pName = "main"},
                                      .layout = G.layout};
    VkResult r = vkCreateComputePipelines(c->device, VK_NULL_HANDLE, 1, &ci, NULL, &G.pipe);
    vkDestroyShaderModule(c->device, m, NULL);
    if (r != VK_SUCCESS) { rt_log("vk_distfade: pipeline failed (%d)", (int)r); return 0; }
    return G.ok = 1;
}

static void free_img(VkCtx *c, FadeImg *f) {
    if (f->view) vkDestroyImageView(c->device, f->view, NULL);
    if (f->img) vmaDestroyImage(c->vma, f->img, f->alloc);
    *f = (FadeImg){0};
}

static void defer_img(FadeImg *f) {
    if (f->view) vk_defer_view(f->view);
    if (f->img) vk_defer_image(f->img, f->alloc);
    *f = (FadeImg){0};
}

static int make_img(VkCtx *c, FadeImg *f, uint32_t w, uint32_t h, VkFormat fmt) {
    VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
                            .format = fmt, .extent = {w, h, 1}, .mipLevels = 1, .arrayLayers = 1,
                            .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
                            .usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT};
    VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
    if (vmaCreateImage(c->vma, &ii, &ai, &f->img, &f->alloc, NULL) != VK_SUCCESS) return 0;
    VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = f->img,
                                .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = fmt,
                                .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    if (vkCreateImageView(c->device, &vi, NULL, &f->view) != VK_SUCCESS) { free_img(c, f); return 0; }
    return 1;
}

static int ensure_imgs(VkCtx *c, uint32_t w, uint32_t h) {
    if (G.w == w && G.h == h && G.state[0].img) return 1;
    for (int i = 0; i < 2; i++) {
        defer_img(&G.depth[i]);
        defer_img(&G.scene[i]);
        defer_img(&G.state[i]);
    }
    G.w = G.h = 0;
    G.has_hist = 0;
    for (int i = 0; i < 2; i++) {
        if (!make_img(c, &G.depth[i], w, h, VK_FORMAT_R32_SFLOAT) ||
            !make_img(c, &G.scene[i], w, h, VK_FORMAT_R16G16B16A16_SFLOAT) ||
            !make_img(c, &G.state[i], w, h, VK_FORMAT_R16G16B16A16_SFLOAT)) {
            for (int k = 0; k < 2; k++) {
                free_img(c, &G.depth[k]);
                free_img(c, &G.scene[k]);
                free_img(c, &G.state[k]);
            }
            return 0;
        }
    }
    VkCommandBuffer cb = vk_upload_begin();
    for (int i = 0; i < 2; i++) {
        img_barrier(cb, G.depth[i].img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                    VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0);
        img_barrier(cb, G.scene[i].img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                    VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0);
        img_barrier(cb, G.state[i].img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                    VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0);
    }
    vk_upload_end();
    G.w = w;
    G.h = h;
    return 1;
}

void vk_distfade_exec(VkExec *ex, const VkExecJob *j) {
    FadeSnap s = read_snap();
    if (!ex || !j || !s.enabled) return;
    if (!j->scene.img || !j->depth.img || !(j->scene.img->usage & VK_IMAGE_USAGE_STORAGE_BIT)) return;
    float px = j->pc[0], py = j->pc[1], zfar = j->pc[2];
    if (!(px > 0.0f) || !(py > 0.0f) || !(zfar > 1.0f)) return;

    VkCtx *c = vk_ctx();
    plat_mutex_lock(&G.lock);
    if (!G.tried) init_distfade(c);
    if (!G.ok || !ensure_imgs(c, j->scene.width, j->scene.height)) {
        plat_mutex_unlock(&G.lock);
        return;
    }

    VkImageView scene_v = vk_exec_target_view(j->scene.img, VK_FORMAT_B10G11R11_UFLOAT_PACK32, VK_IMAGE_VIEW_TYPE_2D,
                                              VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1, 0);
    VkImageView depth_v = vk_exec_target_view(j->depth.img, VK_FORMAT_R32_SFLOAT, VK_IMAGE_VIEW_TYPE_2D,
                                              VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1, 0);
    VkImageView obj_v = j->obj_id.img ? vk_exec_target_view(j->obj_id.img, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_VIEW_TYPE_2D,
                                                            VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1, 0)
                                      : VK_NULL_HANDLE;
    if (!scene_v || !depth_v) { plat_mutex_unlock(&G.lock); return; }

    uint64_t now = plat_now_ns();
    double dt = G.last_ns ? (double)(now - G.last_ns) * 1e-9 : (1.0 / 60.0);
    G.last_ns = now;
    if (dt < 0.001) dt = 0.001;
    if (dt > 0.25) G.has_hist = 0, dt = 1.0 / 60.0;

    int prev = G.ping;
    int cur = !G.ping;
    int valid_prev = G.has_hist && j->reproj_ok;
    int flags = (obj_v ? 1 : 0) | (s.debug ? 2 : 0);

    // ~1.0 second smooth fade-in for newly appearing distant objects (> 45 m)
    float znear = vk_depth_near(j->fr.znear);
    struct {
        float reproj[16];
        float proj[4];
        float size[4];
        float cfg[4];
    } pc;
    memcpy(pc.reproj, j->reproj, sizeof pc.reproj);
    pc.proj[0] = px;
    pc.proj[1] = py;
    pc.proj[2] = znear;
    pc.proj[3] = zfar;
    pc.size[0] = (float)j->scene.width;
    pc.size[1] = (float)j->scene.height;
    pc.size[2] = 1.0f / (float)j->scene.width;
    pc.size[3] = 1.0f / (float)j->scene.height;
    pc.cfg[0] = (float)dt;   // 1.0 s duration
    pc.cfg[1] = 45.0f;       // start distance (metres)
    pc.cfg[2] = valid_prev ? 1.0f : 0.0f;
    pc.cfg[3] = (float)flags;

    VkCommandBuffer cb = ex->cb;
    const VkPipelineStageFlags2 CS = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                ALL = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    VkProfSpan span = vk_prof_begin(cb, PROF_DIST_FADE);

    img_barrier(cb, G.state[cur].img, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, ALL, 0, CS, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
    img_barrier(cb, G.depth[cur].img, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, ALL, 0, CS, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
    img_barrier(cb, G.scene[cur].img, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, ALL, 0, CS, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);

    VkDescriptorImageInfo d[9] = {
        {VK_NULL_HANDLE, scene_v, VK_IMAGE_LAYOUT_GENERAL},
        {G.near_samp, depth_v, VK_IMAGE_LAYOUT_GENERAL},
        {G.near_samp, obj_v ? obj_v : depth_v, VK_IMAGE_LAYOUT_GENERAL},
        {G.near_samp, G.depth[prev].view, VK_IMAGE_LAYOUT_GENERAL},
        {G.lin_samp,  G.scene[prev].view, VK_IMAGE_LAYOUT_GENERAL},
        {G.lin_samp,  G.state[prev].view, VK_IMAGE_LAYOUT_GENERAL},
        {VK_NULL_HANDLE, G.state[cur].view, VK_IMAGE_LAYOUT_GENERAL},
        {VK_NULL_HANDLE, G.depth[cur].view, VK_IMAGE_LAYOUT_GENERAL},
        {VK_NULL_HANDLE, G.scene[cur].view, VK_IMAGE_LAYOUT_GENERAL},
    };
    VkWriteDescriptorSet w[9];
    for (int i = 0; i < 9; i++) {
        w[i] = (VkWriteDescriptorSet){
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstBinding = (uint32_t)i,
            .descriptorCount = 1,
            .descriptorType = (i == 0 || i >= 6) ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo = &d[i],
        };
    }
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, G.pipe);
    rec_push(G.push, cb, VK_PIPELINE_BIND_POINT_COMPUTE, G.layout, 0, 9, w);
    vkCmdPushConstants(cb, G.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof pc, &pc);
    vkCmdDispatch(cb, (j->scene.width + 7) / 8, (j->scene.height + 7) / 8, 1);

    img_barrier(cb, G.state[cur].img, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, CS, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, CS, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    img_barrier(cb, G.depth[cur].img, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, CS, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, CS, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    img_barrier(cb, G.scene[cur].img, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL, CS, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, CS, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    vk_texture_storage_written(j->scene.img);
    img_barrier(cb, j->scene.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                CS, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, ALL, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);

    vk_prof_end(cb, &span, 1);
    ex->recorded += 12;
    G.ping = cur;
    G.has_hist = 1;
    if (!G.logged) {
        G.logged = 1;
        rt_log("vk_distfade: smooth distance fade-in active (%ux%u, ~1.0s fade)", j->scene.width, j->scene.height);
    }
    plat_mutex_unlock(&G.lock);
}

void vk_distfade_release(void) {
    VkCtx *c = vk_ctx();
    if (!c || !G.tried) return;
    plat_mutex_lock(&G.lock);
    for (int i = 0; i < 2; i++) {
        free_img(c, &G.depth[i]);
        free_img(c, &G.scene[i]);
        free_img(c, &G.state[i]);
    }
    if (G.pipe) vkDestroyPipeline(c->device, G.pipe, NULL), G.pipe = VK_NULL_HANDLE;
    if (G.near_samp) vkDestroySampler(c->device, G.near_samp, NULL), G.near_samp = VK_NULL_HANDLE;
    if (G.lin_samp) vkDestroySampler(c->device, G.lin_samp, NULL), G.lin_samp = VK_NULL_HANDLE;
    if (G.layout) vkDestroyPipelineLayout(c->device, G.layout, NULL), G.layout = VK_NULL_HANDLE;
    if (G.dsl) vkDestroyDescriptorSetLayout(c->device, G.dsl, NULL), G.dsl = VK_NULL_HANDLE;
    G.tried = G.ok = G.logged = G.has_hist = 0;
    G.w = G.h = 0;
    plat_mutex_unlock(&G.lock);
}
