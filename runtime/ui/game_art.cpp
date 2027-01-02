#include "ui/game_art.h"

#include <algorithm>
#include <atomic>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <unordered_map>
#include <vector>

#include "imgui_internal.h"   // ImTextCharFromUtf8
#include "ui/menu_bg.h"

static thread_local bool font_bad;   // stb_truetype's asserts only mark the font bad
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_assert(x) ((x) ? (void)0 : (void)(font_bad = true))
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#include "imstb_truetype.h"
#pragma clang diagnostic pop

extern "C" {
#include "coop_lost.h"
#include "mods.h"
#include "platform/platform.h"
#include "ui_art.h"
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
}

namespace game_art {

static const char *const sign_names[SIGN_COUNT] = {
    "IconEquipment_72x72", "IconBow_72x72", "IconShield_72x72", "IconWeapon_72x72", "IconMaterial_72x72",
    "IconCuisine_72x72", "IconRecycle_72x72", "" /* a star, drawn */, "IconSystem_72x72",
    "BonusIcon72_ShieldUp_00", "BonusIcon72_Cool_00", "BonusIcon72_Hot_00", "BonusIcon72_Fire_00", "BonusIcon72_Elect_00",
    "BonusIcon72_Elect2_00", "BonusIcon72_Noise_00", "BonusIcon72_AttackCook_00", "BonusIcon72_AttackCold_00",
    "BonusIcon72_AttackHot_00", "BonusIcon72_AttackThun_00", "BonusIcon72_AttackSp_00", "BonusIcon72_Mountain_00",
    "BonusIcon72_Swim_00", "BonusIcon72_Miasma_00", "BonusIcon72_MiasmaGuard_00", "BonusIcon72_Luminous_00",
    "BonusIcon72_GoGo_00", "BonusIcon72_Sabaku_00", "BonusIcon72_Slip_00", "BonusIcon72_Diving_00", "BonusIcon72_Rupee_00",
    "BonusIcon72_DecreaseZonauEnergy_00",
    "BonusIcon72_Heart_00", "BonusIcon72_HeartRepair_00", "BonusIcon72_Ganbari_00", "BonusIcon72_GanbariEx_00",
    "BonusIcon72_DiamondUp_00", "BonusIcon72_DiamondUpBig_00", "BonusIcon72_Bow_00", "BonusIcon72_Bow5_00", "BonusIcon72_BowBig_00",
    "BonusIcon72_BowSpeed_00", "BonusIcon72_Throw_00", "BonusIcon72_AttackCookBig_00", "BonusIcon72_ShieldCook_00",
    "BonusIcon72_ShieldUpBig_00", "WeaponType_36x36_Sword", "WeaponType_36x36_BigSword", "WeaponType_36x36_Spear"};

// The sizes the views write in, in units of the scale. Text of a size between them is drawn from the next larger face.
// The Game Over face is large, so it has the letters of YOU LOST alone (coop_overlay.cpp), and only text of its size uses it.
struct Face { int font; float size; };
static const Face faces[] = {{UI_FONT_BOLD, 34}, {UI_FONT_BOLD, 15}, {UI_FONT_PLAIN, 20}, {UI_FONT_GAME_OVER, TITLE}};
enum { FACES = sizeof faces / sizeof *faces, WIDE = 2048, GAP = 2 };

struct Letter { float x, y, w, h, advance; short u, v; };   // in pixels of the face, from the pen on the baseline
struct Art {
    std::unordered_map<unsigned, Letter> letter[FACES];
    float pixels[FACES];                      // the size each face was made at
    int sign_x[SIGN_COUNT], sign_y[SIGN_COUNT];
    std::vector<unsigned char> rgba;
    int height;
    std::set<unsigned> letters;
    float scale;
    std::string locale;
};
static Art shown, next;
static std::atomic<int> job;                  // 1 the worker reads, 2 `next` is ready
static bool fresh, tried;
static VkDescriptorSet texture;

// Puts boxes beside each other in lines, the texture growing downwards.
struct Shelf {
    Art &art;
    int x = 0, y = 0, line = 0;
    void put(int w, int h, int *u, int *v) {
        if (x + w > WIDE) x = 0, y += line + GAP, line = 0;
        *u = x, *v = y;
        x += w + GAP, line = std::max(line, h);
        if (y + h > art.height) art.height = y + h, art.rgba.resize((size_t)art.height * WIDE * 4);
    }
    void copy(int u, int v, int w, int h, const unsigned char *coverage) {
        for (int j = 0; j < h; j++)
            for (int i = 0; i < w; i++) {
                unsigned char *p = &art.rgba[((size_t)(v + j) * WIDE + u + i) * 4];
                p[0] = p[1] = p[2] = 255, p[3] = coverage[j * w + i];
            }
    }
};

static void read_font(Shelf &shelf, int which) {
    size_t n = 0;
    std::set<unsigned> title;
    letters(title, coop_lost_text());
    unsigned char *file = ui_art_font(which, &n);
    stbtt_fontinfo font;
    font_bad = false;
    if (file && n > 100 && stbtt_InitFont(&font, file, 0) && !font_bad)
        for (int f = 0; f < FACES; f++) {
            if (faces[f].font != which) continue;
            const float px = shelf.art.pixels[f], k = stbtt_ScaleForMappingEmToPixels(&font, px);
            for (unsigned c : which == UI_FONT_GAME_OVER ? title : shelf.art.letters) {
                const int glyph = stbtt_FindGlyphIndex(&font, (int)c);
                if (!glyph) continue;
                int advance, side, w = 0, h = 0, x = 0, y = 0, u = 0, v = 0;
                stbtt_GetGlyphHMetrics(&font, glyph, &advance, &side);
                unsigned char *bits = stbtt_GetGlyphBitmap(&font, k, k, glyph, &w, &h, &x, &y);
                if (bits) shelf.put(w, h, &u, &v), shelf.copy(u, v, w, h, bits);
                stbtt_FreeBitmap(bits, nullptr);
                shelf.art.letter[f][c] = {(float)x, (float)y, (float)w, (float)h, advance * k, (short)u, (short)v};
            }
        }
    free(file);
}

static void read(void *) {
    const uint64_t t0 = plat_now_ns();
    Shelf shelf{next};
    next.height = 0, next.rgba.clear();
    for (int f = 0; f < FACES; f++) next.letter[f].clear(), next.pixels[f] = fminf(fmaxf(roundf(faces[f].size * next.scale), 8), faces[f].font == UI_FONT_GAME_OVER ? 320 : 96);
    std::vector<unsigned char> signs((size_t)SIGN_COUNT * UI_SIGN * UI_SIGN);
    ui_art_signs(sign_names, SIGN_COUNT, signs.data());
    for (int i = 0; i < SIGN_COUNT; i++) {
        const unsigned char *one = &signs[(size_t)i * UI_SIGN * UI_SIGN];
        next.sign_x[i] = -1;
        if (std::find_if(one, one + UI_SIGN * UI_SIGN, [](unsigned char a) { return a != 0; }) == one + UI_SIGN * UI_SIGN) continue;
        shelf.put(UI_SIGN, UI_SIGN, &next.sign_x[i], &next.sign_y[i]);
        shelf.copy(next.sign_x[i], next.sign_y[i], UI_SIGN, UI_SIGN, one);
    }
    for (int which : {UI_FONT_BOLD, UI_FONT_PLAIN, UI_FONT_GAME_OVER}) read_font(shelf, which);
    rt_log("game art: %zu letters at %.0f, %.0f and %.0f px, texture %dx%d, %.0f ms", next.letter[0].size(), next.pixels[0],
           next.pixels[1], next.pixels[2], (int)WIDE, next.height, (plat_now_ns() - t0) / 1e6);
    job.store(2, std::memory_order_release);
}

void letters(std::set<unsigned> &all, const char *text) {
    while (*text) {
        unsigned c;
        text += ImTextCharFromUtf8(&c, text, nullptr);
        if (c >= ' ') all.insert(c);
    }
}

void warm(float scale, const std::set<unsigned> &want) {
    if (job.load(std::memory_order_acquire) == 2) {
        std::swap(shown, next);
        fresh = tried = true;
        job.store(0);
    }
    const bool other = !tried || fabsf(shown.scale - scale) > .01f || shown.locale != mods_mals_locale();
    if (!job.load() && (other || !std::includes(shown.letters.begin(), shown.letters.end(), want.begin(), want.end()))) {
        next.letters = want;
        if (!other) next.letters.insert(shown.letters.begin(), shown.letters.end());
        next.scale = scale, next.locale = mods_mals_locale();
        job.store(1);
        if (!plat_thread_spawn(read, nullptr, "game art", 0)) read(nullptr);
    }
}

void wanted(const MenuTarget *t, float scale, const std::set<unsigned> &want) {
    warm(scale, want);
    texture = menu_texture(MENU_TEX_ART, t, shown.height ? shown.rgba.data() : nullptr, WIDE, shown.height, fresh);
    fresh = false;
}

bool upload(const MenuTarget *t) {
    if (job.load(std::memory_order_acquire) == 2) {
        std::swap(shown, next);
        fresh = tried = true;
        job.store(0);
    }
    if (!shown.height) return false;
    if (!fresh && menu_texture(MENU_TEX_ART, t, nullptr, 0, 0, false)) return false;
    const uint64_t t0 = plat_now_ns();
    texture = menu_texture(MENU_TEX_ART, t, shown.rgba.data(), WIDE, shown.height, fresh);
    fresh = false;
    if (texture) rt_log("game art: preloaded GPU texture %dx%d in %.1f ms", (int)WIDE, shown.height, (plat_now_ns() - t0) / 1e6);
    return texture != VK_NULL_HANDLE;
}

// The face for a size, -1 when a letter is missing in it: the whole text then goes to the menu's font.
static int face_for(const char *text, float size, bool bold) {
    const int font = size == TITLE ? UI_FONT_GAME_OVER : bold ? UI_FONT_BOLD : UI_FONT_PLAIN;
    int best = -1;
    for (int f = 0; f < FACES; f++) {
        if (faces[f].font != font) continue;
        const bool fits = faces[f].size >= size - .5f;
        if (best < 0 || (fits ? faces[best].size < size - .5f || faces[f].size < faces[best].size
                              : faces[best].size < size - .5f && faces[f].size > faces[best].size)) best = f;
    }
    if (!texture || best < 0) return -1;
    while (*text) {
        unsigned c;
        text += ImTextCharFromUtf8(&c, text, nullptr);
        if (c >= ' ' && !shown.letter[best].count(c)) return -1;
    }
    return best;
}

static float pixels(float size) { return size * (shown.scale > 0 ? shown.scale : 1); }

float width(const char *text, float size, bool bold) {
    const int f = face_for(text, size, bold);
    if (f < 0) return ImGui::GetFont()->CalcTextSizeA(pixels(size), FLT_MAX, 0, text).x;
    float w = 0;
    while (*text) {
        unsigned c;
        text += ImTextCharFromUtf8(&c, text, nullptr);
        if (c >= ' ') w += shown.letter[f][c].advance;
    }
    return w * pixels(size) / shown.pixels[f];
}

float text(ImDrawList *dl, float x, float y, float size, ImU32 color, const char *text, bool bold, float align) {
    const float all = width(text, size, bold);
    const int f = face_for(text, size, bold);
    x = roundf(x - all * align);
    y = roundf(y);
    if (f < 0) {
        ImFont *font = ImGui::GetFont();
        const float px = pixels(size);
        dl->AddText(font, px, ImVec2(x, y - font->Ascent * px / font->FontSize), color, text);
        return all;
    }
    const float k = pixels(size) / shown.pixels[f];
    float pen = x;
    dl->PushTextureID((ImTextureID)texture);
    while (*text) {
        unsigned c;
        text += ImTextCharFromUtf8(&c, text, nullptr);
        if (c < ' ') continue;
        const Letter &l = shown.letter[f][c];
        if (l.w > 0) {
            const ImVec2 p(pen + l.x * k, y + l.y * k);
            dl->PrimReserve(6, 4);
            dl->PrimRectUV(p, ImVec2(p.x + l.w * k, p.y + l.h * k), ImVec2((float)l.u / WIDE, (float)l.v / shown.height),
                           ImVec2((l.u + l.w) / WIDE, (l.v + l.h) / shown.height), color);
        }
        pen += l.advance * k;
    }
    dl->PopTextureID();
    return all;
}

bool has(Sign which) { return which == SIGN_KEY || (texture && which >= 0 && which < SIGN_COUNT && shown.sign_x[which] >= 0); }

void sign(ImDrawList *dl, Sign which, float x, float y, float size, ImU32 color) {
    if (which == SIGN_KEY) {
        ImVec2 p[10];
        for (int i = 0; i < 10; i++) {
            const float a = (float)M_PI * (i / 5.f - .5f), r = size * (i & 1 ? .175f : .375f);
            p[i] = ImVec2(x + r * cosf(a), y + size * .03f + r * sinf(a));
        }
        dl->AddConcavePolyFilled(p, 10, color);
    } else if (has(which)) {
        const float u = (float)shown.sign_x[which], v = (float)shown.sign_y[which], h = size * .5f;
        dl->AddImage((ImTextureID)texture, ImVec2(x - h, y - h), ImVec2(x + h, y + h), ImVec2(u / WIDE, v / shown.height),
                     ImVec2((u + UI_SIGN) / WIDE, (v + UI_SIGN) / shown.height), color);
    }
}

}   // namespace game_art
