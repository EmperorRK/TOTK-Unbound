// What becomes of a draw that samples a target of its own pass (docs/maxwell.md 1.9). Characters, ground and decals of the
// G-buffer do it: they read the albedo, normal or linear depth that the draws before left at their pixel, and mix with it.
// Without care the ground had dark blocks aligned to the screen on an RX 9070, and Tulin's spirit was not there.
//
// If something in the pass wrote the target since the last barrier (VkExec.fb_dirty), there are two ways (VkCtx.feedback):
// - VK_FEEDBACK_LAYOUT. Vulkan has a layout for this, in which a barrier inside the pass is enough. The image has to be in
//   it when the pass begins: the first time costs a new pass, and the image is remembered (VkTexImage.fb_learned).
// - VK_FEEDBACK_RESTART, for GPUs without it: a new pass every time. That comes with a full barrier.
//
// R32F linear depth needs a snapshot when the draw also writes it. A barrier orders earlier draws, but cannot order
// samples against writes of other fragments of this draw. On the RTX 3070, captures of the shrine's soft material
// blend point to those new depths selecting an empty G-buffer, producing flickering black blocks. Keep the normal
// blend and sample the depth before this draw instead. This path handles single-level, single-layer 2D colour
// images; other feedback attachments keep the existing layout/barrier handling.
// The copies are of the context that records whole submissions; a chunk has none.
#include "feedback.h"
#include <stdlib.h>
#include <string.h>
#include "cfg.h"
#include "host.h"
#include "nvn_api.h"
#include "nvn_hmap.h"
#include "vk_msaa.h"
#include "vk_pass.h"
#include "vk_shader_sel.h"
#include "vk_views.h"

#define FB_COPIES 8
typedef struct { VkTexImage img; VmaAllocation alloc; uint64_t used, gen, view_id; } FeedbackCopy;
static FeedbackCopy feedback_copies[FB_COPIES];
static struct { VkImage source; FeedbackCopy *copy; } feedback_reads[8];
static uint32_t feedback_nreads;
static uint64_t feedback_clock, feedback_gen, feedback_view_id;
static struct {
    uint64_t pairs[8][2], key;
    uint32_t count;
} feedback_bindings;
// Reuse the first hazardous draw's snapshot while the frame and attachment set match. This approximates soft
// materials blending against an earlier opaque scene, avoiding a copy and render pass restart for every mesh.
// Writes by draws that read the snapshot themselves are left out of it; mode 2 copies before every draw. A write by
// any other draw or a clear drops it (feedback_snap_written, TOTK_FEEDBACK_SNAP_WRITES): the scene it holds is then
// out of date. Without that, an eligible draw earlier in the frame could snapshot linear depth before the terrain was
// drawn, and the field geoglyphs (fragment shader a3f389d1ef445d5c), which rebuild their position from that depth
// and discard outside their box, vanished in every frame with such a decal before them.
// Measured: game 1.2.1, Hyrule Field near geoglyph 04, frame dump pass 104.
static struct { uint64_t sig, gen; VkImage image; FeedbackCopy *copy; } feedback_pass_snap;
static nvn_hmap feedback_cutouts;

// Compare the actual source-to-view mapping. Copying new pixels into the same view keeps the binding valid.
// Keep the last nonempty mapping so empty draws can use key zero without invalidating a reusable key.
static void feedback_record_bindings(void) {
    uint64_t pairs[8][2];
    for (uint32_t i = 0; i < feedback_nreads; i++) {
        pairs[i][0] = (uint64_t)(uintptr_t)feedback_reads[i].source;
        pairs[i][1] = feedback_reads[i].copy->view_id;
    }
    size_t bytes = feedback_nreads * sizeof pairs[0];
    if (feedback_bindings.count != feedback_nreads || memcmp(feedback_bindings.pairs, pairs, bytes)) {
        memcpy(feedback_bindings.pairs, pairs, bytes);
        feedback_bindings.count = feedback_nreads;
        feedback_bindings.key++;
    }
}

uint64_t feedback_binding_key(const VkExec *ex) {
    return !ex->chunked && feedback_nreads ? feedback_bindings.key : 0;
}

// The first shrine capture implicated a cutout material draw. Classify by fragment termination rather than a
// particular game's shader bytecode hash; self-reading and blended materials are checked separately below.
// FEEDBACK_R32_COPY=2 retains the old all-material snapshot path for comparison.
static int feedback_is_cutout(const GfxShader *fs) {
    if (!feedback_cutouts.klen) nvn_hm_init(&feedback_cutouts, sizeof fs);
    uintptr_t cached = (uintptr_t)nvn_hm_get(&feedback_cutouts, &fs);
    if (cached) return (int)cached - 1;
    uint64_t words;
    const uint32_t *w = gfx_shader_spirv(fs, &words);
    int cutout = 0;
    for (uint64_t i = 5; i < words;) {
        uint32_t n = w[i] >> 16, op = w[i] & 0xffff;
        if (!n || i + n > words) { cutout = 1; break; }
        // OpKill, OpTerminateInvocation, OpDemoteToHelperInvocation (SPIR-V).
        if (op == 252 || op == 4416 || op == 5380) { cutout = 1; break; }
        i += n;
    }
    nvn_hm_put(&feedback_cutouts, &fs, (void *)(uintptr_t)(cutout + 1));
    return cutout;
}

// A wrong linear-depth read only shows up when the draw mixes its result with the G-buffer instead of replacing it.
// TotK does that two ways: fixed-function blending on the target, or a shader that samples a colour target it also
// writes and blends in the shader. The second way has blend_en = 0 and no discard, so neither the cutout test nor a
// blend test sees it; a shrine whose floor is drawn that way kept flickering. Both ways write what they sample, which
// is the hazard itself, so such a draw gets a snapshot. The linear-depth attachment is left out of that test: every
// eligible draw samples and writes it, and that alone does not colour the floor.
static int feedback_blended(const VkPipeState *s, uint32_t mask) {
    for (int i = 0; i < 8; i++)
        if (!(mask >> i & 1) && (s->color.blend_en >> i & 1) && vk_pipeline_target_wmask(s, i)) return 1;
    return 0;
}

// The captured self-blending shrine material reads and writes two G-buffer colours as well as linear depth.
// A single self-read colour also occurs in the field and is insufficient to identify this material.
static int feedback_reads_own_colour(const VkExec *ex, uint32_t mask, uint32_t wmask) {
    uint32_t colours = mask & wmask & 0xff;
    if (!(colours & (colours - 1))) return 0;
    uint32_t count = 0;
    for (; colours; colours &= colours - 1) {
        uint32_t i = (uint32_t)__builtin_ctz(colours);
        const VkTexImage *src = ex->color[i].img;
        if (src && src->format != VK_FORMAT_R32_SFLOAT && ++count == 2) return 1;
    }
    return 0;
}

// The present's frame counter and current attachment images. This is a reuse heuristic, not a content version:
// clears and writes to unchanged attachments do not change it. Snapshot-induced pass restarts keep the signature.
static uint64_t feedback_pass_sig(const VkExec *ex) {
    uint64_t h = 0xcbf29ce484222325ull ^ (uint64_t)__atomic_load_n(&gfx_counters.frames, __ATOMIC_RELAXED);
    h = (h ^ ex->pass_ncolor) * 0x100000001b3ull;
    for (uint32_t i = 0; i < 8; i++)
        h = (h ^ (uint64_t)(uintptr_t)(i < ex->pass_ncolor ? ex->color[i].image : VK_NULL_HANDLE)) * 0x100000001b3ull;
    return (h ^ (uint64_t)(uintptr_t)ex->depth.image) * 0x100000001b3ull;
}

// TOTK_FEEDBACK_DEBUG=1: one line per distinct shader/attachment/decision at its first sighting,
// plus a running summary. A player's run then says which feedback draws the snapshot covers and what copying every
// eligible material would cost there.
static struct {
    uint64_t draws, eligible, copied, cutout, blended, own, skipped, stale, last[8];
    struct { const GfxShader *fs; uint32_t mask, wmask, blend_en; uint8_t ncolor, cut, blend, copied; } seen[48];
    int nseen;
} fb_stat;

static int feedback_debug(void) {
    static int on = -1;
    if (on < 0) {
        const char *v = cfg_get("TOTK_FEEDBACK_DEBUG");
        on = v && *v && strcmp(v, "0");
    }
    return on;
}

static uint64_t feedback_spv_hash(const GfxShader *fs) {
    uint64_t words, h = 0xcbf29ce484222325ull;
    const uint32_t *w = gfx_shader_spirv(fs, &words);
    for (uint64_t i = 5; i < words; i++) h = (h ^ w[i]) * 0x100000001b3ull;
    return h;
}

static void feedback_note(const VkPipeState *s, const GfxShader *fs, uint32_t mask, uint32_t wmask,
                          int cut, int blend, int copied) {
    for (int i = 0; i < fb_stat.nseen; i++)
        if (fb_stat.seen[i].fs == fs && fb_stat.seen[i].mask == mask && fb_stat.seen[i].wmask == wmask &&
            fb_stat.seen[i].blend_en == s->color.blend_en && fb_stat.seen[i].copied == copied) return;
    if (fb_stat.nseen >= 48) return;
    uint8_t ncolor = 0;
    for (int i = 0; i < 8; i++) if (s->color_fmt[i]) ncolor = (uint8_t)(i + 1);
    fb_stat.seen[fb_stat.nseen++] = (typeof(fb_stat.seen[0])){fs, mask, wmask, s->color.blend_en, ncolor,
                                                              (uint8_t)cut, (uint8_t)blend, (uint8_t)copied};
    rt_log("vk_exec: feedback draw spv=%016llx ncolor=%u cutout=%d blend=%d mask=%#x wmask=%#x blend_en=%#x "
           "fmt=%d,%d,%d,%d,%d,%d,%d,%d copied=%#x", (unsigned long long)feedback_spv_hash(fs), ncolor, cut, blend,
           mask, wmask, s->color.blend_en, s->color_fmt[0], s->color_fmt[1], s->color_fmt[2], s->color_fmt[3],
           s->color_fmt[4], s->color_fmt[5], s->color_fmt[6], s->color_fmt[7], copied);
}

static void feedback_window(void) {
    static uint64_t calls;
    if (++calls & 4095 || !feedback_debug()) return;
    rt_log("vk_exec: feedback window: %llu feedback draws, %llu eligible attachments, %llu snapshots taken, "
           "%llu skipped (not cutout, blended or self-readable), %llu cutout shaders, %llu blended draws, "
           "%llu draws reading their own colour, %llu reusable snapshots dropped by a later write",
           (unsigned long long)(fb_stat.draws - fb_stat.last[0]), (unsigned long long)(fb_stat.eligible - fb_stat.last[1]),
           (unsigned long long)(fb_stat.copied - fb_stat.last[2]), (unsigned long long)(fb_stat.skipped - fb_stat.last[6]),
           (unsigned long long)(fb_stat.cutout - fb_stat.last[3]),
           (unsigned long long)(fb_stat.blended - fb_stat.last[4]), (unsigned long long)(fb_stat.own - fb_stat.last[5]),
           (unsigned long long)(fb_stat.stale - fb_stat.last[7]));
    fb_stat.last[7] = fb_stat.stale;
    fb_stat.last[0] = fb_stat.draws, fb_stat.last[1] = fb_stat.eligible, fb_stat.last[2] = fb_stat.copied;
    fb_stat.last[3] = fb_stat.cutout, fb_stat.last[4] = fb_stat.blended, fb_stat.last[5] = fb_stat.own;
    fb_stat.last[6] = fb_stat.skipped;
}

// TOTK_FEEDBACK_SNAP_WRITES: 1 (the default) drops the reusable snapshot at a write by another draw or a clear of
// its source; 0 keeps it for the rest of the frame, as before.
static int feedback_snap_writes(void) {
    static int on = -1;
    if (on < 0) on = cfg_int("TOTK_FEEDBACK_SNAP_WRITES");
    return on;
}

// The reusable snapshot (feedback_pass_snap) no longer matches its source: the next eligible draw copies again.
static void feedback_snap_written(void) {
    feedback_pass_snap.copy = NULL;
    if (feedback_debug()) fb_stat.stale++;
}

// A clear of colour attachment slot of the open pass (vk_passes.c clear) changes what a snapshot of it holds.
void vk_exec_feedback_cleared(const VkExec *ex, uint32_t slot) {
    if (!ex->chunked && feedback_pass_snap.copy && slot < 8 && ex->color[slot].image == feedback_pass_snap.image &&
        feedback_snap_writes())
        feedback_snap_written();
}

typedef struct { VkImage image; VmaAllocation alloc; VkvImage *views; } FeedbackRetired;
static void feedback_retired_free(void *arg) {
    FeedbackRetired *r = arg;
    VkCtx *c = vk_ctx();
    vkv_free(r->views);
    vmaDestroyImage(c->vma, r->image, r->alloc);
    free(r);
}

// Remove cached views now, but keep their handles and the image until the submission being recorded has finished.
static void feedback_copy_release(FeedbackCopy *f, uint64_t fence) {
    if (!f->img.image) return;
    FeedbackRetired *r = malloc(sizeof *r);
    if (!r) rt_fatal("vk: out of memory");
    *r = (FeedbackRetired){f->img.image, f->alloc, NULL};
    vk_texture_lock();
    r->views = vkv_take(r->image);
    vk_texture_unlock();
    if (fence) vk_completion_add(fence, feedback_retired_free, r);
    else feedback_retired_free(r);
    memset(f, 0, sizeof *f);
}

void feedback_copies_release(VkCtx *c) {
    (void)c;
    for (int i = 0; i < FB_COPIES; i++) feedback_copy_release(&feedback_copies[i], 0);
    feedback_nreads = 0;
    memset(&feedback_pass_snap, 0, sizeof feedback_pass_snap);
    nvn_hm_clear(&feedback_cutouts, NULL);
}

static FeedbackCopy *feedback_copy_get(VkExec *ex, const VkTexImage *src) {
    FeedbackCopy *best = NULL;
    for (int i = 0; i < FB_COPIES; i++) {
        FeedbackCopy *f = &feedback_copies[i];
        if (f->used == feedback_clock) continue;   // another attachment of this draw already uses it
        if (f->img.image && f->img.width == src->width && f->img.height == src->height) { best = f; break; }
        if (!best || f->used < best->used) best = f;
    }
    if (!best) rt_fatal("vk: too many linear-depth feedback attachments");
    if (!best->img.image || best->img.width != src->width || best->img.height != src->height) {
        feedback_copy_release(best, ex->fence);
        VkImageCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
            .format = VK_FORMAT_R32_SFLOAT, .extent = {src->width, src->height, 1}, .mipLevels = 1, .arrayLayers = 1,
            .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT};
        VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
        if (vmaCreateImage(vk_ctx()->vma, &ci, &ai, &best->img.image, &best->alloc, NULL) != VK_SUCCESS)
            rt_fatal("vk: linear-depth feedback snapshot allocation failed");
        rt_log("vk_exec: linear-depth feedback snapshot %ux%u", src->width, src->height);
    }
    // A recreated VkImage can get a recycled handle. A changed swizzle or view type can select a different view
    // even on a reused image, so renew the binding identity independently of the copied contents.
    if (!best->view_id || best->img.view_type != src->view_type || best->img.aspect != src->aspect ||
        best->img.alpha_one != src->alpha_one || memcmp(best->img.chan, src->chan, sizeof src->chan) ||
        memcmp(best->img.swz, src->swz, sizeof src->swz)) best->view_id = ++feedback_view_id;
    VkImage image = best->img.image;
    best->img = *src;   // preserve the texture's swizzle and sampled-view metadata
    best->img.image = image;
    best->img.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    best->used = feedback_clock;
    return best;
}

static int feedback_copy_mode(void) {
    static int on = -1;
    if (on < 0) on = cfg_int("TOTK_FEEDBACK_R32_COPY");
    return on;
}

// Whether feedback_snapshot could act on a draw of the current pass: a cheap test before the texture scan. The debug
// counters cover every pass.
static int feedback_snapshot_possible(const VkExec *ex) {
    if (!feedback_copy_mode()) return 0;
    if (feedback_debug()) return 1;
    for (uint32_t i = 0; i < ex->pass_ncolor; i++)
        if (ex->color[i].img && ex->color[i].img->format == VK_FORMAT_R32_SFLOAT) return 1;
    return 0;
}

static uint32_t feedback_snapshot(VkExec *ex, const GfxShader *fs, uint32_t mask) {
    if (!mask) return 0;
    int on = feedback_copy_mode();
    if (!on) return 0;
    VkPipeState s = ex->pipe;
    s.fs = fs;
    uint32_t wmask = 0, elig = 0;
    for (uint32_t i = 0; i < ex->pass_ncolor; i++) {
        const VkExecTarget *t = &ex->color[i];
        const VkTexImage *src = t->img;
        if (vk_pipeline_target_wmask(&s, (int)i)) wmask |= 1u << i;
        if (!(mask >> i & 1) || !(wmask >> i & 1) || !src || src->format != VK_FORMAT_R32_SFLOAT ||
            src->type != VK_IMAGE_TYPE_2D || src->levels != 1 || src->layers != 1 || src->samples != 1 ||
            src->image != t->image || !(src->usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT)) continue;
        elig |= 1u << i;
    }
    int debug = feedback_debug();
    if (!elig && !debug) return 0;
    int cut = feedback_is_cutout(fs);
    int blend = feedback_blended(&s, mask);
    int own = feedback_reads_own_colour(ex, mask, wmask);
    int skip = on == 1 && !cut && !blend && !own;
    if (debug) {
        uint64_t n = (uint64_t)__builtin_popcount(elig);
        fb_stat.draws++, fb_stat.cutout += (uint64_t)cut, fb_stat.blended += (uint64_t)blend;
        fb_stat.own += (uint64_t)own;
        fb_stat.eligible += n;
        if (skip) fb_stat.skipped += n;
        if (!elig || skip) feedback_note(&s, fs, mask, wmask, cut, blend, 0);
    }
    if (!elig || skip) return 0;
    feedback_clock++;
    uint32_t copied = 0;
    uint64_t sig = on == 1 ? feedback_pass_sig(ex) : 0;
    typeof(feedback_pass_snap) cached = feedback_pass_snap;
    if (on == 1 && cached.copy && cached.sig == sig && cached.copy->gen == cached.gen && cached.copy->img.image)
        for (uint32_t i = 0; i < 8; i++)
            if ((elig >> i & 1) && cached.image == ex->color[i].img->image) {
                // Reserve before allocating any other attachment, including lower-numbered ones.
                cached.copy->used = feedback_clock;
                break;
            }
    for (uint32_t i = 0; i < 8; i++) {
        if (!(elig >> i & 1)) continue;
        const VkTexImage *src = ex->color[i].img;
        copied |= 1u << i;
        // Two attachment slots may name the same image: one snapshot serves both.
        int found = 0;
        for (uint32_t k = 0; k < feedback_nreads; k++) if (feedback_reads[k].source == src->image) found = 1;
        if (found) continue;
        // Bind the cached snapshot without another copy. Reserve it so another attachment cannot overwrite it.
        if (on == 1 && cached.copy && cached.sig == sig && cached.image == src->image &&
            cached.copy->gen == cached.gen && cached.copy->img.image) {
            feedback_reads[feedback_nreads++] = (typeof(feedback_reads[0])){src->image, cached.copy};
            continue;
        }
        FeedbackCopy *f = feedback_copy_get(ex, src);
        f->gen = ++feedback_gen;
        vk_exec_barrier(ex);   // end rendering and put the source in GENERAL before the copy
        VkImageMemoryBarrier2 ib = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
            .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
            .srcAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT,
            .dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT, .dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = f->img.image, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        VkDependencyInfo di = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &ib};
        vkCmdPipelineBarrier2(ex->cb, &di);
        VkImageCopy region = {.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .extent = {src->width, src->height, 1}};
        vkCmdCopyImage(ex->cb, src->image, VK_IMAGE_LAYOUT_GENERAL, f->img.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
        ex->recorded += 2;
        if (debug) fb_stat.copied++;
        feedback_reads[feedback_nreads++] = (typeof(feedback_reads[0])){src->image, f};
        if (on == 1) feedback_pass_snap = (typeof(feedback_pass_snap)){sig, f->gen, src->image, f};
    }
    if (debug) feedback_note(&s, fs, mask, wmask, cut, blend, (int)copied);
    feedback_record_bindings();
    if (!ex->in_pass) vk_exec_pass_begin(ex);   // the full barrier makes new copies visible to fragment sampling
    return copied;
}

// A new pass, behind a full barrier
static void begin_again(VkExec *ex) {
    vk_exec_pass_end(ex);
    if (ex->pass_samples > 1) vk_msaa_flush(ex);
    vk_exec_pass_begin(ex);
    ex->fr.fb_restarts++;
}

static void remember(const VkExec *ex, uint32_t attachments) {
    for (; attachments; attachments &= attachments - 1) {
        int i = __builtin_ctz(attachments);
        VkTexImage *img = (VkTexImage *)(i == 8 ? &ex->depth : &ex->color[i])->img;
        if (img && img->fb_usage) img->fb_learned = 1;
    }
}

uint32_t feedback_prepare(VkExec *ex, VkprReads *reads, const GfxShader *fs) {
    const int mode = vk_ctx()->feedback, layout = mode == VK_FEEDBACK_LAYOUT;
    // The copies are of the one context that records whole submissions. Chunks are recorded at the same time, and each begins
    // the pass it lands in anew.
    const int copies = !ex->chunked;
    if (copies) feedback_window(), feedback_nreads = 0;
    if (mode == VK_FEEDBACK_OFF || !fs || !ex->in_pass) return 0;
    // Usually nothing was written and nothing is in the layout. A draw that itself writes what it samples needs its copy
    // even then.
    if (!(ex->fb_dirty | ex->fbl_mask) && !(copies && feedback_snapshot_possible(ex))) return 0;
    uint32_t sampled = vkpr_sampled(reads, ex, NVN_STAGE_FS, fs);
    if (copies) sampled &= ~feedback_snapshot(ex, fs, sampled);
    const uint32_t stale = sampled & ex->fb_dirty;
    ex->fr.fb_draws += stale != 0;
    if (ex->pass_samples > 1) {
        // What is drawn into are images with more samples, and what is sampled are the game's. Nothing goes in a circle, but
        // the game's have to be brought up to date.
        if (stale) begin_again(ex);
        return 0;
    }
    if (stale & ~(layout ? ex->fbl_mask : 0)) {
        if (layout) remember(ex, stale);
        begin_again(ex);
    }
    return layout ? sampled & ex->fbl_mask : 0;
}

// The draw writes the target the pass's copy was made of, without sampling the copy: it is out of date.
static void copy_outdated(const VkExec *ex, const VkPipeState *s) {
    if (ex->chunked || !feedback_pass_snap.copy || !feedback_snap_writes()) return;
    for (uint32_t k = 0; k < feedback_nreads; k++)
        if (feedback_reads[k].copy == feedback_pass_snap.copy) return;
    for (uint32_t i = 0; i < ex->pass_ncolor; i++)
        if (ex->color[i].image == feedback_pass_snap.image && vk_pipeline_target_wmask(s, (int)i)) {
            feedback_snap_written();
            return;
        }
}

uint32_t feedback_written(VkExec *ex, const VkPipeState *s, uint32_t sampled) {
    if (vk_ctx()->feedback == VK_FEEDBACK_OFF) return 0;
    copy_outdated(ex, s);
    if (ex->depth.image && (s->ds.st || (s->ds.dt && s->ds.dw))) ex->fb_dirty |= 1u << 8;
    // All of them only for a draw that may be cut into runs. The rest is done with those not marked yet: finding out which
    // channels a state writes is the dear part.
    uint32_t colors = 0;
    for (uint32_t left = ((1u << ex->pass_ncolor) - 1) & (sampled ? ~0u : ~ex->fb_dirty); left; left &= left - 1) {
        int i = __builtin_ctz(left);
        if (ex->color[i].image && vk_pipeline_target_wmask(s, i)) colors |= 1u << i;
    }
    ex->fb_dirty |= colors;
    return sampled ? colors : 0;
}

// The copy of a target that the draw being prepared samples in its place (feedback_prepare).
const VkTexImage *vk_exec_snapshot_of(const VkExec *ex, VkImage image) {
    for (uint32_t i = 0; !ex->chunked && i < feedback_nreads; i++)
        if (feedback_reads[i].source == image) return &feedback_reads[i].copy->img;
    return NULL;
}
