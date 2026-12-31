// HDR output (TOTK_HDR=1): the window shows HDR10 (Rec. 2020 colours, PQ brightness), and highlights go above the white of
// the HUD. TOTK_HDR counts at start; TOTK_HDR_PEAK_NITS (the most the display does), TOTK_HDR_GAME_NITS (white in the
// game's picture), TOTK_HDR_UI_NITS (white in HUD and menu) and TOTK_HDR_HUE count at once. Without TOTK_HDR nothing of
// this runs.
//
// What the game does (docs/architecture.md, "HDR"): it tonemaps its scene into a float target, scales that up, draws the
// HUD into another float target, and copies this one into the 8-bit window texture with one last draw. What we do:
//   vk_hdr_shader.c   the tonemap keeps what is brighter than white, and nothing after it cuts that off
//   here              the present shows the float target that last draw copied, instead of the 8-bit copy
//   vk_hdr_pass.c     the present turns it into PQ, and puts our menu over it
// A last draw that is no such copy (menus, movies) shows the window texture itself, at the HUD's white.
#include "vk_hdr.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "cfg.h"
#include "gfx.h"
#include "host.h"
#include "nvn_api.h"
#include "platform/platform.h"
#include "vk_color_grade.h"
#include "vk_exec.h"

// ---- settings
static int wanted = -1;   // -1: not read yet

int vk_hdr_wanted(void) {
    if (wanted < 0) wanted = cfg_bool("TOTK_HDR");
    return wanted;
}

void vk_hdr_off(void) { wanted = 0; }

// Every recorded draw asks for these, so a reader takes no lock. One that reads while they change may get some old and
// some new values, for one draw.
static float setting[4];
static unsigned setting_of = ~0u;   // cfg_version they are from
static PlatMutex setting_lock = PLAT_MUTEX_INIT;

HdrNits vk_hdr_nits(void) {
    const unsigned now = cfg_version();
    if (__atomic_load_n(&setting_of, __ATOMIC_ACQUIRE) != now) {
        plat_mutex_lock(&setting_lock);
        static const char *const name[] = {"TOTK_HDR_PEAK_NITS", "TOTK_HDR_GAME_NITS", "TOTK_HDR_UI_NITS"};
        for (int i = 0; i < 3; i++) __atomic_store_n(&setting[i], fmaxf((float)cfg_double(name[i]), 80.0f), __ATOMIC_RELAXED);
        __atomic_store_n(&setting[3], fminf(fmaxf((float)cfg_double("TOTK_HDR_HUE"), 0.0f), 100.0f) / 100.0f, __ATOMIC_RELAXED);
        __atomic_store_n(&setting_of, now, __ATOMIC_RELEASE);
        plat_mutex_unlock(&setting_lock);
    }
    float v[4];
    for (int i = 0; i < 4; i++) v[i] = __atomic_load_n(&setting[i], __ATOMIC_RELAXED);
    return (HdrNits){v[0], v[1], v[2], v[3]};
}

void vk_hdr_support(float out[4]) {   // 1.0 in the picture is the HUD's white, as the HUD is drawn over it with values up to 1
    const HdrNits n = vk_hdr_nits();
    out[0] = n.game / n.ui, out[1] = fmaxf(n.peak / n.game, 1.0f), out[2] = n.hue, out[3] = 0;
}

static float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

// Lock-free cache of RenoDX / PsychoV parameters, refreshed whenever cfg_version() changes.
static float reno_cache[16];
static unsigned reno_of = ~0u;
static PlatMutex reno_lock = PLAT_MUTEX_INIT;

void vk_hdr_reno_support(float out[16]) {
    const unsigned now = cfg_version();
    if (__atomic_load_n(&reno_of, __ATOMIC_ACQUIRE) != now) {
        plat_mutex_lock(&reno_lock);
        const char *tm = cfg_value("TOTK_HDR_TONEMAPPER");
        const char *gm = cfg_value("TOTK_HDR_GAMMA");
        const char *cl = cfg_value("TOTK_HDR_CLAMP");
        const float exp_p = clampf((float)cfg_double("TOTK_HDR_EXPOSURE"), 50.0f, 200.0f);
        const float hl_p = clampf((float)cfg_double("TOTK_HDR_HIGHLIGHTS"), 0.0f, 100.0f);
        const float sh_p = clampf((float)cfg_double("TOTK_HDR_SHADOWS"), 0.0f, 100.0f);
        const float ct_p = clampf((float)cfg_double("TOTK_HDR_CONTRAST"), 0.0f, 100.0f);
        const float sa_p = clampf((float)cfg_double("TOTK_HDR_SATURATION"), 0.0f, 100.0f);
        const float hs_p = clampf((float)cfg_double("TOTK_HDR_HIGHLIGHT_SATURATION"), 0.0f, 100.0f);
        const float fl_p = clampf((float)cfg_double("TOTK_HDR_FLARE"), 0.0f, 100.0f);
        const float bl_p = clampf((float)cfg_double("TOTK_HDR_BLOWOUT"), 0.0f, 100.0f);
        const float sb_p = clampf((float)cfg_double("TOTK_HDR_SDR_BLEND"), 0.0f, 60.0f);
        const float vs_p = clampf((float)cfg_double("TOTK_HDR_VANILLA_SATURATION"), 0.0f, 100.0f);
        const float bm_p = clampf((float)cfg_double("TOTK_HDR_BLOOM"), 0.0f, 200.0f);
        const float v[16] = {
            !strcmp(tm, "renodx") ? 1.0f : 0.0f,
            exp_p / 100.0f,
            hl_p * 0.02f,
            sh_p * 0.02f,
            ct_p * 0.02f,
            sa_p * 0.02f,
            1.0f - hs_p * 0.02f,
            0.10f * powf(fl_p * 0.02f, 10.0f),
            !strcmp(gm, "2.4") ? 2.0f : !strcmp(gm, "2.2") ? 1.0f : 0.0f,
            bl_p / 100.0f,
            sb_p / 100.0f,
            vs_p / 100.0f,
            bm_p / 100.0f,
            !strcmp(cl, "bt2020") ? 1.0f : 0.0f,
            0.0f,
            0.0f,
        };
        for (int i = 0; i < 16; i++) __atomic_store_n(&reno_cache[i], v[i], __ATOMIC_RELAXED);
        __atomic_store_n(&reno_of, now, __ATOMIC_RELEASE);
        plat_mutex_unlock(&reno_lock);
    }
    for (int i = 0; i < 16; i++) out[i] = __atomic_load_n(&reno_cache[i], __ATOMIC_RELAXED);
}

// ---- live HDR presets (hdr_look1..hdr_look3, 18 space-separated ints)
// Order: tm(0=vanilla,1=renodx) exp hl sh ct sat hsat flare hue blowout sdr_blend van_sat bloom clamp(0=709,1=2020)
//        peak game ui gamma(0=off,1=2.2,2=2.4). peak/game/ui = 0 means keep current display nits.
typedef struct { int v[18]; } HdrLook;
static const HdrLook k_reno_default = {{1, 100, 50, 50, 50, 50, 50, 0, 70, 65, 18, 100, 100, 0, 0, 0, 0, 0}};
static const HdrLook k_preset_off = {{0, 100, 50, 50, 50, 50, 50, 0, 70, 0, 18, 100, 100, 0, 0, 0, 0, 0}};
static const char *const k_look_keys[3] = {"TOTK_HDR_LOOK1", "TOTK_HDR_LOOK2", "TOTK_HDR_LOOK3"};
static int last_preset_slot = 1;

static int parse_look(const char *s, HdrLook *out) {
    if (!s || !*s) return 0;
    HdrLook l = k_reno_default;
    int n = sscanf(s, "%d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d",
                   &l.v[0], &l.v[1], &l.v[2], &l.v[3], &l.v[4], &l.v[5], &l.v[6], &l.v[7], &l.v[8],
                   &l.v[9], &l.v[10], &l.v[11], &l.v[12], &l.v[13], &l.v[14], &l.v[15], &l.v[16], &l.v[17]);
    if (n < 14) return 0;
    *out = l;
    return 1;
}

static HdrLook current_look(void) {
    const char *tm = cfg_value("TOTK_HDR_TONEMAPPER");
    const char *gm = cfg_value("TOTK_HDR_GAMMA");
    const char *cl = cfg_value("TOTK_HDR_CLAMP");
    return (HdrLook){{
        !strcmp(tm, "renodx") ? 1 : 0,
        (int)lround(cfg_double("TOTK_HDR_EXPOSURE")),
        (int)lround(cfg_double("TOTK_HDR_HIGHLIGHTS")),
        (int)lround(cfg_double("TOTK_HDR_SHADOWS")),
        (int)lround(cfg_double("TOTK_HDR_CONTRAST")),
        (int)lround(cfg_double("TOTK_HDR_SATURATION")),
        (int)lround(cfg_double("TOTK_HDR_HIGHLIGHT_SATURATION")),
        (int)lround(cfg_double("TOTK_HDR_FLARE")),
        (int)lround(cfg_double("TOTK_HDR_HUE")),
        (int)lround(cfg_double("TOTK_HDR_BLOWOUT")),
        (int)lround(cfg_double("TOTK_HDR_SDR_BLEND")),
        (int)lround(cfg_double("TOTK_HDR_VANILLA_SATURATION")),
        (int)lround(cfg_double("TOTK_HDR_BLOOM")),
        !strcmp(cl, "bt2020") ? 1 : 0,
        (int)lround(cfg_double("TOTK_HDR_PEAK_NITS")),
        (int)lround(cfg_double("TOTK_HDR_GAME_NITS")),
        (int)lround(cfg_double("TOTK_HDR_UI_NITS")),
        !strcmp(gm, "2.4") ? 2 : !strcmp(gm, "2.2") ? 1 : 0,
    }};
}

static int look_matches(const HdrLook *cur, const HdrLook *ref, int off_mode) {
    for (int i = 0; i < 18; i++) {
        if (off_mode && (i == 10 || i == 11 || i == 13)) continue;   // Off leaves sdr_blend, vanilla_sat, clamp alone
        if ((i == 14 || i == 15 || i == 16) && ref->v[i] == 0) continue;   // 0 = keep current display nits
        if (cur->v[i] != ref->v[i]) return 0;
    }
    return 1;
}

static void set_int_cfg(const char *key, int val) {
    char buf[32];
    snprintf(buf, sizeof buf, "%d", val);
    cfg_set(key, buf);
}

int vk_hdr_preset_last_slot(void) { return last_preset_slot >= 1 && last_preset_slot <= 3 ? last_preset_slot : 1; }

int vk_hdr_preset_current(void) {
    const HdrLook cur = current_look();
    if (look_matches(&cur, &k_preset_off, 1)) return 0;
    for (int i = 0; i < 3; i++) {
        HdrLook slot = k_reno_default;
        parse_look(cfg_value(k_look_keys[i]), &slot);
        if (look_matches(&cur, &slot, 0)) return i + 1;
    }
    return 4;   // Custom
}

void vk_hdr_preset_apply(int slot) {
    HdrLook l = k_preset_off;
    const int off_mode = slot <= 0 || slot > 3;
    if (!off_mode) {
        last_preset_slot = slot;
        l = k_reno_default;
        parse_look(cfg_value(k_look_keys[slot - 1]), &l);
    }
    cfg_set("TOTK_HDR_TONEMAPPER", l.v[0] ? "renodx" : "vanilla");
    set_int_cfg("TOTK_HDR_EXPOSURE", l.v[1]);
    set_int_cfg("TOTK_HDR_HIGHLIGHTS", l.v[2]);
    set_int_cfg("TOTK_HDR_SHADOWS", l.v[3]);
    set_int_cfg("TOTK_HDR_CONTRAST", l.v[4]);
    set_int_cfg("TOTK_HDR_SATURATION", l.v[5]);
    set_int_cfg("TOTK_HDR_HIGHLIGHT_SATURATION", l.v[6]);
    set_int_cfg("TOTK_HDR_FLARE", l.v[7]);
    set_int_cfg("TOTK_HDR_HUE", l.v[8]);
    set_int_cfg("TOTK_HDR_BLOWOUT", l.v[9]);
    if (!off_mode) {
        set_int_cfg("TOTK_HDR_SDR_BLEND", l.v[10]);
        set_int_cfg("TOTK_HDR_VANILLA_SATURATION", l.v[11]);
        cfg_set("TOTK_HDR_CLAMP", l.v[13] ? "bt2020" : "bt709");
    }
    set_int_cfg("TOTK_HDR_BLOOM", l.v[12]);
    if (l.v[14] >= 400) set_int_cfg("TOTK_HDR_PEAK_NITS", l.v[14]);
    if (l.v[15] >= 80) set_int_cfg("TOTK_HDR_GAME_NITS", l.v[15]);
    if (l.v[16] >= 80) set_int_cfg("TOTK_HDR_UI_NITS", l.v[16]);
    cfg_set("TOTK_HDR_GAMMA", l.v[17] == 2 ? "2.4" : l.v[17] == 1 ? "2.2" : "off");
    cfg_save();
    rt_log("hdr: applied live HDR preset %s", off_mode ? "off (Vanilla)" : slot == 1 ? "1" : slot == 2 ? "2" : "3");
}

int vk_hdr_preset_save(int slot) {
    if (slot < 1 || slot > 3) slot = vk_hdr_preset_last_slot();
    last_preset_slot = slot;
    const HdrLook cur = current_look();
    char buf[256];
    snprintf(buf, sizeof buf, "%d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d",
             cur.v[0], cur.v[1], cur.v[2], cur.v[3], cur.v[4], cur.v[5], cur.v[6], cur.v[7], cur.v[8],
             cur.v[9], cur.v[10], cur.v[11], cur.v[12], cur.v[13], cur.v[14], cur.v[15], cur.v[16], cur.v[17]);
    cfg_set(k_look_keys[slot - 1], buf);
    cfg_save();
    rt_log("hdr: saved current HDR look to preset %d", slot);
    return slot;
}

// ---- the display
static volatile int32_t active;   // the window shows HDR10

void vk_hdr_set_active(int on) { plat_xchg32(&active, on); }   // from swapchain.c
int vk_hdr_active(void) { return plat_cas32(&active, 0, 0); }

int vk_hdr_surface_format(const VkSurfaceFormatKHR *f, uint32_t n, VkSurfaceFormatKHR *out) {
    if (!vk_hdr_wanted()) return 0;
    const VkSurfaceFormatKHR *best = NULL;   // R in the low bits before R in the high bits
    for (uint32_t i = 0; i < n; i++)
        if (f[i].colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT &&
            ((f[i].format == VK_FORMAT_A2B10G10R10_UNORM_PACK32 && (!best || best->format != f[i].format)) ||
             (f[i].format == VK_FORMAT_A2R10G10B10_UNORM_PACK32 && !best)))
            best = &f[i];
    if (best) *out = *best;
    static int told;
    if (!told) {
        told = 1;
        char list[1024] = "";
        for (uint32_t i = 0, at = 0; i < n && at < sizeof list - 32; i++)
            at += (uint32_t)snprintf(list + at, sizeof list - at, " %d/%d", (int)f[i].format, (int)f[i].colorSpace);
        rt_log("hdr: surface formats (VkFormat/VkColorSpaceKHR):%s", list);
        if (best) rt_log("hdr: HDR10 swapchain (format %d)", (int)best->format);
        else
            rt_log("hdr: the display offers no HDR10 format, so the picture stays SDR (Windows: turn on \"Use HDR\" in the "
                   "display settings; Linux: a Wayland compositor with colour management and HDR on)");
    }
    return best != NULL;
}

void vk_hdr_metadata(VkSwapchainKHR sc, int new_sc) {   // tells the display what to expect: at every present, sent when it changed
    static unsigned sent = ~0u;
    const unsigned now = cfg_set_version();
    if (!vk_ctx()->has_hdr_metadata || (!new_sc && now == sent)) return;
    sent = now;
    const PFN_vkSetHdrMetadataEXT send = (PFN_vkSetHdrMetadataEXT)vkGetDeviceProcAddr(vk_ctx()->device, "vkSetHdrMetadataEXT");
    if (!send) return;
    const HdrNits n = vk_hdr_nits();
    send(vk_ctx()->device, 1, &sc, &(VkHdrMetadataEXT){
        .sType = VK_STRUCTURE_TYPE_HDR_METADATA_EXT,
        .displayPrimaryRed = {0.708f, 0.292f}, .displayPrimaryGreen = {0.170f, 0.797f}, .displayPrimaryBlue = {0.131f, 0.046f},   // Rec. 2020
        .whitePoint = {0.3127f, 0.3290f},   // D65
        .maxLuminance = n.peak, .maxContentLightLevel = n.peak, .maxFrameAverageLightLevel = n.game});
}

// ---- which picture is shown
// For each window texture, the float picture that its last draw copied. The last one in the game's order counts: parts of
// a frame are recorded at the same time, so an earlier draw can come here after a later one.
enum { WINDOWS = 4 };
static struct { VkImage win, src; VkFormat fmt; uint64_t fence; uint32_t pos; } copied[WINDOWS];   // no win: free
static PlatMutex copied_lock = PLAT_MUTEX_INIT;
int vk_hdr_track;   // vk_exec_draw.c calls vk_hdr_draw: from the first present on

static int is_float(VkFormat f) {
    return f == VK_FORMAT_B10G11R11_UFLOAT_PACK32 || f == VK_FORMAT_R16G16B16A16_SFLOAT || f == VK_FORMAT_R32G32B32A32_SFLOAT;
}

// The only texture the draw's fragment shader reads, if it is an ordinary 2D one: null when there are others.
static const VkTexImage *only_texture(VkExec *ex, const VkPipeInfo *info) {
    enum { TYPE = 0x7ff, PLAIN_2D = 3 };   // GfxShaderRes.type without its flags above, and a 2D float texture's
    const GfxShaderRes *one = NULL;
    for (uint32_t i = 0; i < info->n_bindings; i++) {
        const VkPipeBinding *b = &info->bindings[i];
        if (b->kind != GFX_RES_TEX || b->stage != GFX_STAGE_FS || !b->res) continue;
        if (one || b->count > 1) return NULL;
        one = b->res;
    }
    if (!one || (one->type & TYPE) != PLAIN_2D || one->separate || one->slot < 0 || one->slot >= 128 || !ex->tex[1][one->slot]) return NULL;
    return vk_texture_by_id(NVN_HANDLE_TEX(ex->tex[1][one->slot]), NULL, NULL);
}

void vk_hdr_draw(VkExec *ex, const VkPipeInfo *info) {
    const VkExecTarget *to = &ex->color[0];
    int mine = 0;
    for (int i = 0; i < WINDOWS && to->image; i++) mine |= __atomic_load_n(&copied[i].win, __ATOMIC_RELAXED) == to->image;
    if (!mine) return;   // nearly every draw
    VkImage src = VK_NULL_HANDLE;
    VkFormat fmt = VK_FORMAT_UNDEFINED;
    const VkTexImage *t = only_texture(ex, info);
    if (t && !t->gone && t->width == to->width && t->height == to->height && t->samples == 1 &&
        !vk_color_alias_sample(t, NULL, &src, &fmt) && is_float(t->format))   // the colour grade may show another picture for it
        src = t->image, fmt = t->format;
    plat_mutex_lock(&copied_lock);
    for (int i = 0; i < WINDOWS; i++)
        if (copied[i].win == to->image && (ex->fence > copied[i].fence || (ex->fence == copied[i].fence && ex->pos >= copied[i].pos)))
            copied[i].src = src, copied[i].fmt = fmt, copied[i].fence = ex->fence, copied[i].pos = ex->pos;
    plat_mutex_unlock(&copied_lock);
}

static int find(VkImage win) {   // under the lock; -1: not there
    for (int i = 0; i < WINDOWS; i++)
        if (copied[i].win == win) return i;
    return -1;
}

void vk_hdr_present_source(const VkTexImage *win, VkImage *image, VkFormat *format) {
    if (!win->image || (!vk_hdr_wanted() && !vk_color_sdr10_wanted())) return;
    vk_hdr_track = 1;
    plat_mutex_lock(&copied_lock);
    int i = find(win->image);
    if (i < 0 && (i = find(VK_NULL_HANDLE)) >= 0) __atomic_store_n(&copied[i].win, win->image, __ATOMIC_RELAXED);   // watched from now on
    // the copy stays after this: the game may present the same picture again
    const int other = i >= 0 && copied[i].src && (vk_hdr_active() || vk_color_sdr10_active());
    if (other) *image = copied[i].src, *format = copied[i].fmt;
    plat_mutex_unlock(&copied_lock);
    static int told;
    if (other && !told) told = 1, rt_log("hdr/sdr10: the present reads the game's float picture (fmt %d)", (int)*format);
}

int vk_hdr_copy_source(VkImage win, VkImage *src, VkFormat *fmt) {
    plat_mutex_lock(&copied_lock);
    const int i = win ? find(win) : -1;
    if (i >= 0) *src = copied[i].src, *fmt = copied[i].fmt;
    plat_mutex_unlock(&copied_lock);
    return i >= 0 && *src && vk_hdr_active();
}

void vk_hdr_image_gone(VkImage image) {
    if (!vk_hdr_track || !image) return;   // before the first present nothing is noted
    plat_mutex_lock(&copied_lock);
    for (int i = 0; i < WINDOWS; i++) {
        if (copied[i].src == image) copied[i].src = VK_NULL_HANDLE;
        if (copied[i].win == image) {
            copied[i].src = VK_NULL_HANDLE, copied[i].fence = 0, copied[i].pos = 0;
            __atomic_store_n(&copied[i].win, VK_NULL_HANDLE, __ATOMIC_RELAXED);
        }
    }
    plat_mutex_unlock(&copied_lock);
}
