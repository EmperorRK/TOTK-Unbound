// The game's own lamps as data. After its half-size lighting pass the game draws a sphere for each torch, lantern, fire
// and glowing thing in view, which adds that light to the pass's light image (17 in one frame at Hateno's campfire at
// night), and the block bound to that draw says where the light stands, how far it reaches and what colour it has. This file reads those blocks at the draws, so an
// effect can use the lights (the volumetric fog, vk_vfog.c, and their ray-traced shadows, vk_hwrt.c).
//
// The block is cGamePointLight of the game's AglLightShader file (fragment uniform slot 1; the file is byte-identical in
// 1.2.1 and 1.4.3). Rows:
//   0  x the drawn sphere's radius (m, 1.05 times the reach), y 1 / reach squared, z and w: metres and strength of the wall check below
//   3  rgb colour times strength, w the light's size: nearer than this (m) it grows no further. A street lamp has a
//      size of 1 cm and a colour of some 70000, so its light one metre off, colour * size^2, is 7; a torch has 100
//   1, 2  xyz two corners of a box in the world around a light with a wall check; not read here
//   4  xyz the light's world position
//   5  xyz the same in view space, w: bias (m) of the wall check
//   6  w: width (m) of the wall check's soft edge
// The game's own falloff at distance d: colour * min(row3.w / d, 1)^2 * (1 - (d / reach)^4)^2.
// Lights with a wall check come with a cube texture that holds, for each direction in the world (scaled so that its
// longest axis is 1), how far the light gets before it meets a wall. It is coarse, 3x3 values a side, and the game lets
// the light on for 4 m past the wall. Lamps further off are drawn without it.
//
// Other kinds of light share the pass and the slot with blocks of their own (docs/pipeline.md, "The game's lamps"). A block
// counts as a point light only when its rows agree with each other: row 0.y with row 0.x, and row 5 with row 4 through the
// frame's camera. No shader hash or address is involved.
//
// The head light (the Zonai light, a golem's head) is a spotlight whose block is cGameHeadLight, in view space alone:
//   4  y 1 / reach squared, z the light's size (m), w how fast it falls off along the beam
//   5  rgb colour times strength
//   6  xyz the tip of its cone, 1.3 m behind the Zonai light's lens; 7  xyz the unit direction of the beam
//   8  x how fast it falls off toward the cone's edge, y and z the cone: clamp(cos * y - z)
//   9  xyz the light itself: its reflection comes from there and its range is counted from there
//   10 y reach / size
//   12 x how far from row 9 it goes on in full, y over how many metres more it ends: the game's own check for a wall
// It is handed out only for the ray-traced shadows, and gets the player's colour with the point lights.
//
// The lights handed out are the CHOSEN nearest. A light's weight falls to 0 toward the distance of the first one that is
// left out, and follows changes over FADE_S, so a light neither appears nor goes at once when the choice changes.
#include "vk_gamelights.h"

#include <math.h>
#include <string.h>

#include "cfg.h"
#include "gfx.h"
#include "host.h"
#include "platform/platform.h"
#include "vk_exec.h"
#include "vk_frame.h"
#include "vk_hwrt.h"
#include "vk_memory.h"
#include "vk_pass.h"
#include "vk_textures.h"
#include "vk_vfog.h"

enum { MAX_SEEN = 256, MAX_TRACK = 64, CHOSEN = 12, GL_RING = 16, ROWS = 8, SPOT_ROWS = 13 };
#define FADE_S 0.25f
#define SAME_M 0.75f   // a light found this near to one of the frame before is that one, moved

typedef struct { float r[SPOT_ROWS][4]; int tex, spot; uint64_t addr; } Seen;   // a point light has the first ROWS
typedef struct { float pos[3], reach, col[3], size, wall[4], w; int tex, on, spot; float dir[3], from[3], beam[7]; } Track;

// Written by the thread that replays or scans, which also plans: no lock
static Seen seen[MAX_SEEN];
static int nseen;
static uint64_t seen_frame;
static Track track[MAX_TRACK];
static int ntrack;
static VkGameLights ring[GL_RING];
static int ring_at;

// The cube texture the draw's fragment shader samples (type 5, 0x100 would be an array), as a texture slot number, or -1
static int cube_of(const VkExec *ex, const GfxShader *fs) {
    const GfxShaderRes *r;
    int n = fs ? gfx_shader_resources(fs, GFX_RES_TEX, &r) : 0;
    for (int i = 0; i < n; i++)
        if ((r[i].type & 0x1ff) == 5 && !r[i].separate && r[i].slot >= 0 && r[i].slot < 128)
            return (int)(ex->tex[1][r[i].slot] & 0xfffff);   // 1: NVN's fragment stage
    return -1;
}

// The block of a head light: a unit vector, and numbers no other kind has in these places
static int is_spot(const float r[SPOT_ROWS][4]) {
    const float *d = r[7], len = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    for (int i = 4; i < SPOT_ROWS; i++)
        for (int k = 0; k < 3; k++)
            if (!(fabsf(r[i][k]) < 1e6f)) return 0;
    return fabsf(len - 1.0f) < 2e-3f && r[4][1] > 1e-6f && r[4][1] < 25.0f && r[4][2] > 0 && r[4][3] > 0 && r[4][3] < 100.0f &&
           r[5][0] >= 0 && r[5][1] >= 0 && r[5][2] >= 0 && r[8][0] > 0 && r[8][1] > 0 && r[10][1] > 1.0f &&
           fabsf(r[10][1] * r[4][2] * sqrtf(r[4][1]) - 1.0f) < 0.01f && r[12][1] != 0;
}

// The colour and strength a player gives the lamps (lamp_strength, lamp_tint, lamp_hue), read when a setting changes. The
// scan and the serial replay share one thread. The hue scale is the sky's.
static float strength = 1, tint, hue[3];
static int colors_on(void) {
    static unsigned seen_cfg = ~0u;
    unsigned v = cfg_version();
    if (seen_cfg != v) {
        seen_cfg = v;
        strength = fminf(fmaxf((float)cfg_double("TOTK_LAMP_STRENGTH"), 0), 300) / 100;
        tint = fminf(fmaxf((float)cfg_double("TOTK_LAMP_TINT"), 0), 100) / 100;
        vk_frame_tint((float)cfg_double("TOTK_LAMP_HUE"), 1, hue);
    }
    return (strength != 1 || tint != 0) && !vk_hwrt_test_lamp_colors_off();
}

// The colour in a row of the draw's own copy of the block, and in s: from the game's toward the chosen hue at the same
// luminance, times the strength
static void recolor(Seen *s, const p_bind_buf *u, int row) {
    float *c = s->r[row], y = 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2], rgb[3];
    for (int i = 0; i < 3; i++) rgb[i] = strength * ((1 - tint) * c[i] + tint * y * hue[i]);
    if (vk_usnap_lamp(u->addr, u->size, row, rgb)) memcpy(c, rgb, sizeof rgb);
}

// A point light's rows 4 and 5 name one place by the draw's own view-to-world rows: checked before its copy is changed
static int places_agree(const Seen *s, const p_bind_buf *camera) {
    const uint8_t *bytes = camera->size < 160 ? NULL : vk_usnap_bytes(camera->addr, 160);
    if (!bytes) return 0;
    float m[3][4];
    const float *v = s->r[5];
    memcpy(m, bytes + 7 * 16, sizeof m);
    for (int i = 0; i < 3; i++) {
        float w = m[i][0] * v[0] + m[i][1] * v[1] + m[i][2] * v[2] + m[i][3];
        if (!(fabsf(w - s->r[4][i]) < 0.1f)) return 0;
    }
    return 1;
}

static void look(const VkExec *ex, const GfxShader *fs) {
    if (ex->pass_ncolor != 3) return;
    // The lamps' pass by its targets: diffuse and reflected light, layers 0 and 1 of one image, and an RGBA8. The size is
    // left open: the blocks prove themselves
    const VkExecTarget *a = &ex->color[0], *b = &ex->color[1];
    if (a->format != VK_FORMAT_B10G11R11_UFLOAT_PACK32 || !a->image || a->image != b->image ||
        a->base_layer || b->base_layer != 1 || ex->color[2].format != VK_FORMAT_R8G8B8A8_UNORM)
        return;
    int edit = colors_on();
    if (!edit && !vk_vfog_lamps_wanted() && !vk_hwrt_game_lights_wanted()) return;
    uint64_t frame = __atomic_load_n(&gfx_counters.frames, __ATOMIC_RELAXED);
    if (frame != seen_frame) seen_frame = frame, nseen = 0;   // a frame without the late stage left its lights
    const p_bind_buf *u = &ex->ubo[1][1];
    const size_t point = ROWS * sizeof seen[0].r[0];
    if (!u->addr || u->size < point || !mem_guest_readable(u->addr, point)) return;
    Seen overflow, *s = nseen < MAX_SEEN ? &seen[nseen] : &overflow;
    const uint8_t *copy;
    s->spot = 0;
    int shadows = vk_hwrt_game_lights_wanted();
    if (u->size >= sizeof s->r && (edit || shadows) && mem_guest_readable(u->addr, sizeof s->r)) {
        copy = edit ? vk_usnap_bytes(u->addr, sizeof s->r) : NULL;
        memcpy(s->r, copy ? copy : (const uint8_t *)(uintptr_t)u->addr, sizeof s->r);
        s->spot = is_spot(s->r);
        if (s->spot && copy) recolor(s, u, 5);
    }
    if (s->spot) {
        if (!shadows || nseen == MAX_SEEN) return;
        for (int i = 0; i < nseen; i++)
            if (seen[i].addr == u->addr) return;
        s->addr = u->addr, s->tex = -1, nseen++;
        return;
    }
    copy = edit ? vk_usnap_bytes(u->addr, point) : NULL;
    memcpy(s->r, copy ? copy : (const uint8_t *)(uintptr_t)u->addr, point);
    float reach = s->r[0][0], k = s->r[0][1] * reach * reach;
    if (!(reach > 0.05f && reach < 1000.0f && k > 0.5f && k < 2.0f)) return;
    for (int i = 0; i < 3; i++)
        if (!(s->r[3][i] >= 0 && s->r[3][i] < 1e6f) || !(fabsf(s->r[4][i]) < 1e5f) || !(fabsf(s->r[5][i]) < 1e5f)) return;
    if (copy && places_agree(s, &ex->ubo[1][0])) recolor(s, u, 3);
    if (nseen == MAX_SEEN) return;
    for (int i = 0; i < nseen; i++)   // the same light drawn again (its reflections, its mask)
        if (seen[i].addr == u->addr) return;
    s->addr = u->addr;
    s->tex = cube_of(ex, fs);
    nseen++;
}

int vk_gamelights_draw(VkExec *ex, VkFxDraw *d) {
    if (!ex->chunked) look(ex, d->has_fs ? d->fs : NULL);   // chunks record out of order: their scan looks instead
    return 0;
}

void vk_gamelights_scan_draw(VkExec *ex, const GfxShader *fs) { look(ex, fs); }

static void to_view(const VkFrame *f, const float w[3], float v[3]) {
    for (int i = 0; i < 3; i++)
        v[i] = f->view[i * 4] * w[0] + f->view[i * 4 + 1] * w[1] + f->view[i * 4 + 2] * w[2] + f->view[i * 4 + 3];
}

// Back from view space: the rows hold a rotation and a shift
static void to_world(const VkFrame *f, const float v[3], int shift, float w[3]) {
    for (int i = 0; i < 3; i++) {
        w[i] = 0;
        for (int k = 0; k < 3; k++) w[i] += f->view[k * 4 + i] * (v[k] - (shift ? f->view[k * 4 + 3] : 0.0f));
    }
}

static float dist3(const float a[3], const float b[3]) {
    float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return sqrtf(x * x + y * y + z * z);
}

// The light of the frame before that this one is, or a new one
static Track *track_of(const float pos[3], int spot) {
    Track *best = NULL;
    float d = SAME_M;
    for (int i = 0; i < ntrack; i++) {
        float e = dist3(track[i].pos, pos);
        if (!track[i].on && track[i].spot == spot && e < d) d = e, best = &track[i];
    }
    if (best || ntrack == MAX_TRACK) return best;
    best = &track[ntrack++];
    memset(best, 0, sizeof *best);
    best->spot = spot;
    return best;
}

int vk_gamelights_plan(const VkFrame *f, int again) {
    static uint64_t last;
    uint64_t now = plat_now_ns();
    float dt = fminf((float)(now - last) * 1e-9f, 0.1f);
    int cut = now - last > 1000000000ull;   // the first frame after a pause or a load: no fade
    last = now;
    for (int i = 0; i < ntrack; i++) track[i].on = 0;
    int n = 0;
    for (int i = 0; i < nseen; i++) {
        const Seen *s = &seen[i];
        float v[3];
        if (s->spot) {
            if (s->r[5][0] + s->r[5][1] + s->r[5][2] <= 0) continue;
            n++;
            to_world(f, s->r[6], 1, v);
            Track *t = track_of(v, 1);
            if (!t) continue;
            t->on = 1, t->reach = 1.0f / sqrtf(s->r[4][1]), t->size = s->r[4][2], t->tex = -1;
            memcpy(t->pos, v, sizeof t->pos), memcpy(t->col, s->r[5], sizeof t->col);
            to_world(f, s->r[7], 0, t->dir), to_world(f, s->r[9], 1, t->from);
            const float beam[7] = {s->r[8][0], s->r[8][1], s->r[8][2], s->r[4][3], s->r[10][1], s->r[12][0], s->r[12][1]};
            memcpy(t->beam, beam, sizeof t->beam);
            continue;
        }
        to_view(f, s->r[4], v);
        if (dist3(v, s->r[5]) > 0.05f + 0.01f * dist3(s->r[4], f->cam_world)) continue;   // another kind of block
        if (s->r[3][0] + s->r[3][1] + s->r[3][2] <= 0) continue;
        n++;
        Track *t = track_of(s->r[4], 0);
        if (!t) continue;
        t->on = 1, t->reach = 1.0f / sqrtf(s->r[0][1]), t->size = s->r[3][3], t->tex = s->tex;
        memcpy(t->pos, s->r[4], sizeof t->pos), memcpy(t->col, s->r[3], sizeof t->col);
        t->wall[0] = s->r[0][3], t->wall[1] = s->r[0][2], t->wall[2] = s->r[5][3], t->wall[3] = s->r[6][3];
    }
    if (!again) nseen = 0;

    // The distance of the first light left out, by insertion into the CHOSEN + 1 nearest
    float near[CHOSEN + 1];
    int m = 0;
    for (int i = 0; i < ntrack; i++) {
        if (!track[i].on) continue;
        float d = dist3(track[i].pos, f->cam_world);
        int k = m < CHOSEN + 1 ? m++ : CHOSEN + 1;
        if (k == CHOSEN + 1 && d >= near[CHOSEN]) continue;
        if (k == CHOSEN + 1) k = CHOSEN;
        for (; k > 0 && near[k - 1] > d; k--) near[k] = near[k - 1];
        near[k] = d;
    }
    float edge = m == CHOSEN + 1 ? near[CHOSEN] : 1e9f;

    VkGameLights *g = &ring[ring_at = (ring_at + 1) % GL_RING];
    g->n = 0, g->seen = n;
    for (int i = 0; i < ntrack; i++) {
        Track *t = &track[i];
        float d = dist3(t->pos, f->cam_world);
        float to = t->on ? fminf(fmaxf((edge - d) / (0.15f * edge + 0.5f), 0.0f), 1.0f) : 0.0f;
        t->w = cut ? to : t->w + fminf(fmaxf(to - t->w, -dt / FADE_S), dt / FADE_S);
        if (t->w <= 0 && !t->on) {
            track[i--] = track[--ntrack];
            continue;
        }
        if (t->w <= 0 || g->n == VK_GAMELIGHTS_MAX) continue;
        VkGameLight *o = &g->l[g->n++];
        to_view(f, t->pos, o->pos);
        o->reach = t->reach, o->size = t->size, o->fade = t->w, o->tex = t->tex;
        memcpy(o->col, t->col, sizeof o->col), memcpy(o->wall, t->wall, sizeof o->wall);
        o->spot = t->spot;
        if (!t->spot) continue;
        for (int k = 0; k < 3; k++) o->dir[k] = f->view[k * 4] * t->dir[0] + f->view[k * 4 + 1] * t->dir[1] + f->view[k * 4 + 2] * t->dir[2];
        to_view(f, t->from, o->from), memcpy(o->beam, t->beam, sizeof o->beam);
    }
    return g->n ? ring_at + 1 : 0;
}

const VkGameLights *vk_gamelights_get(int plan) { return plan > 0 ? &ring[plan - 1] : NULL; }

// A view of a lamp's wall cube, or null when the slot holds no cube
VkImageView vk_gamelights_wall_view(int tex) {
    view_t v;
    int has = 0;
    const VkTexImage *t = tex >= 0 ? vk_texture_by_id(tex, &v, &has) : NULL;
    if (!t || !t->image || t->samples != 1 || !(t->usage & VK_IMAGE_USAGE_SAMPLED_BIT)) return VK_NULL_HANDLE;
    if (t->view_type != VK_IMAGE_VIEW_TYPE_CUBE && t->view_type != VK_IMAGE_VIEW_TYPE_CUBE_ARRAY) return VK_NULL_HANDLE;
    uint32_t base = has && v.set_layers ? v.min_layer : 0, level = has && v.set_levels ? v.base_level : 0;
    if (base + 6 > t->layers || level >= t->levels) return VK_NULL_HANDLE;
    return vk_exec_target_view(t, t->format, VK_IMAGE_VIEW_TYPE_CUBE, VK_IMAGE_ASPECT_COLOR_BIT, level, base, 6, 0);
}
