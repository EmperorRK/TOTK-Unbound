// The inventory's tabs for bows, shields, weapons, materials and food, drawn anew. What is carried stands in a list at
// the left with its uses left and its strength, and Link beside it with what he holds; materials and food stand in rows
// with a large picture of the one in hand. The game's own grid runs on under it (inv_items.c): its cursor follows the item
// in hand and opens its window with what can be done with an item; that one is drawn here too, with the game's choices.
#include "ui/item_screen.h"

#include <stdio.h>
#include <string.h>

#include <atomic>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "ui/armor_screen.h"
#include "ui/food_amount.h"
#include "ui/gear_row.h"
#include "ui/held_items.h"
#include "ui/item_search.h"
#include "ui/material_scroll.h"
#include "ui/menu_bg.h"
#include "ui/pouch_draw.h"

extern "C" {
#include "armor_sets.h"
#include "cfg.h"
#include "host.h"
#include "inv_cam.h"
#include "inv_items.h"
#include "inv_item3d.h"
#include "item_pouch.h"
#include "platform/platform.h"
#include "ui_art.h"
#include "ui_text.h"
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
}

namespace item_screen {

using game_art::Sign;
using namespace pouch_draw;

// ---- what the game's files say about the items seen so far, with their pictures in one texture

static const int CELL = 192, ACROSS = 21;
struct Known { ItemData data; int cell; bool metadata_ready, elixir; };   // cell: its picture's place, -1 without one
static std::unordered_map<std::string, Known> known;
static std::unordered_map<std::string, int> icon_cells;           // shared physical icon files, not per-alias textures
static std::vector<unsigned char> icons;
static int cells;
static bool new_icons, warm_done;
static unsigned generation;                  // of known

enum AnimTex {
    AT_WARP_GLOW, AT_WARP_OUT, AT_WARP_TEXT, AT_WARP_CORE, AT_WARP_FRAME,
    AT_SEAL_GLOW, AT_SEAL_LETTERS, AT_SEAL_PARTICLES, AT_FLASH,
    AT_ENV_GLOW1, AT_ENV_GLOW2, AT_CIRCLE, AT_SAGE_DROP, AT_COUNT
};
static const char *const anim_names[AT_COUNT] = {
    "DLC_WarpMarker_003_5glow", "DLC_WarpMarker_003_5_Out", "DLC_WarpMarker_003_5_Text",
    "DLC_WarpMarker_003_5_Core", "DLC_WarpMarker_003_5_Frame",
    "DungeonClearSealGlow", "DungeonClearSealLetters_00", "DungeonClearSealParticles_00", "flash",
    "Nt_EnvGlow_01", "Nt_EnvGlow_02", "Target_Circle144_00", "SageWillPouchIcon_00"
};
static int anim_cell[AT_COUNT] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
static bool anim_loaded, anim_want;
static std::vector<unsigned char> anim_reading;

struct Read { std::string actor; ItemData data; std::vector<unsigned char> icon; bool icon_only = false; std::string icon_name; bool elixir = false; };
struct CachedPic { std::string key; std::vector<unsigned char> rgba; };
static std::vector<Read> reading;            // the worker's while job is 1
static std::vector<CachedPic> cache_reading; // fused weapon/shield & dynamic key-item captures loaded from disk cache
static std::unordered_set<std::string> cache_tried;
static std::atomic<int> job;                 // 1 the worker reads, 2 it is done

static std::string cache_dir_path(void) {
    const RtConfig *cfg = rt_config();
    return cfg && cfg->profile[0] ? std::string(cfg->profile) + "/cache/inv-icons" : "";
}
static std::string cache_file_path(const std::string &key) {
    const std::string dir = cache_dir_path();
    return dir.empty() ? "" : dir + "/" + key + ".rgba";
}
static void save_cached(const std::string &key, const unsigned char *rgba) {
    static bool dir_made;
    const std::string dir = cache_dir_path();
    if (dir.empty()) return;
    if (!dir_made) plat_file_mkdir_p(dir.c_str()), dir_made = true;
    const std::string path = dir + "/" + key + ".rgba";
    if (FILE *f = fopen(path.c_str(), "wb")) {
        fwrite(rgba, 1, (size_t)INV_PICTURE * INV_PICTURE * 4, f);
        fclose(f);
    }
}

static void read(void *) {
    const uint64_t t0 = plat_now_ns();
    int pictures = 0, cached = 0;
    std::unordered_set<std::string> decoded;
    for (Read &r : reading) {
        if (!r.icon_only) item_data(r.actor.c_str(), &r.data);
        char name[ARMOR_ACTOR];
        if (!armor_icon_name(r.actor.c_str(), name)) {
            if (!r.icon_only) r.elixir = armor_icon_elixir(r.actor.c_str()) != 0;
            continue;
        }
        r.icon_name = name;
        // The same base map/schema/food icon is decoded once per physical filename.
        if (icon_cells.count(r.icon_name) || !decoded.insert(r.icon_name).second) continue;
        r.icon.assign((size_t)CELL * CELL * 4, 0);
        if (armor_icon(name, r.icon.data(), CELL * 4, CELL)) pictures++;
        else r.icon.clear();
    }
    const size_t bytes = (size_t)INV_PICTURE * INV_PICTURE * 4;
    for (CachedPic &c : cache_reading) {
        const std::string path = cache_file_path(c.key);
        if (path.empty()) continue;
        if (FILE *f = fopen(path.c_str(), "rb")) {
            c.rgba.resize(bytes);
            if (fread(c.rgba.data(), 1, bytes, f) == bytes) cached++;
            else c.rgba.clear();
            fclose(f);
        }
    }
    if (anim_want) {
        anim_reading.assign((size_t)AT_COUNT * CELL * CELL * 4, 0);
        ui_art_rgba(anim_names, AT_COUNT, anim_reading.data(), CELL);
    }
    rt_log("item screen: read %zu items (%d pictures, %d cached captures), %.0f ms", reading.size(), pictures, cached, (plat_now_ns() - t0) / 1e6);
    job.store(2, std::memory_order_release);
}

static unsigned char *new_cell(int *cell) {   // the next free picture's place
    const int pitch = CELL * ACROSS * 4;
    *cell = cells++;
    const size_t rows = (size_t)(cells + ACROSS - 1) / ACROSS;
    if (icons.size() < rows * CELL * pitch) icons.resize(rows * CELL * pitch);
    return icons.data() + (size_t)(*cell / ACROSS) * CELL * pitch + *cell % ACROSS * CELL * 4;
}
static void scale_picture(const unsigned char *rgba, unsigned char *to, int pitch) {
    const float k = (float)INV_PICTURE / CELL;
    for (int y = 0; y < CELL; y++)
        for (int x = 0; x < CELL; x++) {
            const float sx = std::clamp((x + .5f) * k - .5f, 0.f, INV_PICTURE - 1.001f), sy = std::clamp((y + .5f) * k - .5f, 0.f, INV_PICTURE - 1.001f);
            const int ix = (int)sx, iy = (int)sy;
            const float fx = sx - ix, fy = sy - iy, w[4] = {(1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy};
            float sum[3] = {}, a = 0;
            for (int c = 0; c < 4; c++) {
                const unsigned char *t = rgba + ((iy + c / 2) * INV_PICTURE + ix + c % 2) * 4;
                const float wa = w[c] * t[3];
                a += wa;
                for (int i = 0; i < 3; i++) sum[i] += wa * t[i];
            }
            unsigned char *out = to + (size_t)y * pitch + x * 4;
            for (int i = 0; i < 3; i++) out[i] = a > 0 ? (unsigned char)(sum[i] / a + .5f) : 0;
            out[3] = (unsigned char)(a + .5f);
        }
}
// The game's pictures of weapons, bows and shields as they are, each under its own name and that of the part on it.
static std::unordered_map<std::string, int> taken;
static std::string with_part(const char *actor, const char *part) { return std::string(actor) + "+" + part; }
static void put_taken(const std::string &key, const unsigned char *rgba) {
    const int pitch = CELL * ACROSS * 4;
    auto was = taken.find(key);
    int cell = was == taken.end() ? -1 : was->second;
    unsigned char *to = cell < 0 ? new_cell(&cell) : icons.data() + (size_t)(cell / ACROSS) * CELL * pitch + cell % ACROSS * CELL * 4;
    scale_picture(rgba, to, pitch);
    taken[key] = cell;
    new_icons = true;
}
static void take_pictures(void) {
    static InvPicture *p = new InvPicture;
    while (inv_items_picture(p)) {
        const std::string key = with_part(p->actor, p->part);
        put_taken(key, p->rgba);
        save_cached(key, p->rgba);
    }
}

static void take_in(void) {
    const int pitch = CELL * ACROSS * 4;
    for (Read &r : reading) {
        Known k = {r.data, -1, !r.icon_only, r.elixir};
        if (!r.icon_name.empty()) {
            auto existing = icon_cells.find(r.icon_name);
            if (existing != icon_cells.end()) {
                k.cell = existing->second;
            } else {
                if (!r.icon.empty()) {
                    unsigned char *at = new_cell(&k.cell);
                    for (int y = 0; y < CELL; y++) memcpy(at + (size_t)y * pitch, r.icon.data() + (size_t)y * CELL * 4, CELL * 4);
                    new_icons = true;
                }
                icon_cells.emplace(r.icon_name, k.cell);
            }
        }
        if (k.cell < 0 && !r.icon_only) inv_items_need_picture(r.actor.c_str());
        known[r.actor] = k;
    }
    reading.clear();
    for (CachedPic &c : cache_reading)
        if (!c.rgba.empty() && !taken.count(c.key)) put_taken(c.key, c.rgba.data());
    cache_reading.clear();
    if (anim_want) {
        const size_t stride = (size_t)CELL * CELL * 4;
        for (int i = 0; i < AT_COUNT; i++) {
            const unsigned char *src = anim_reading.data() + (size_t)i * stride;
            bool any = false;
            for (size_t p = 3; p < stride && !any; p += 4) any = src[p] != 0;
            if (!any) continue;
            unsigned char *at = new_cell(&anim_cell[i]);
            for (int y = 0; y < CELL; y++) memcpy(at + (size_t)y * pitch, src + (size_t)y * CELL * 4, CELL * 4);
            new_icons = true;
        }
        anim_reading.clear();
        anim_want = false;
        anim_loaded = true;
    }
    generation++;
}

// ---- the tab that is up

static struct {
    ItemPouch pouch;
    std::string query;
    bool loading_names;
    bool have;                 // the pouch and all that is known about it are there
    int tab, at;               // at: the item in hand, index into pouch.item
    unsigned opened;
    uint64_t seen, appeared;
    float scroll;
    bool still;                // the next picture stands where it belongs, without gliding there
    std::vector<float> focus;  // per item: 0 beside, 1 in hand
} v = {.tab = -1};

static const Known *about(const char *actor) {
    auto it = known.find(actor);
    return it == known.end() ? nullptr : &it->second;
}

// Elixirs share a single actor, while the vanilla icon is chosen by the effect suffix.
static std::string icon_actor(const Item &it, int tab) {
    if (tab != ITEM_FOOD || !it.bonus) return it.actor;
    const char *effect = item_word(it.bonus);
    if (!*effect) return it.actor;
    const Known *base = about(it.actor);
    if (!base || !base->elixir) return it.actor;
    std::string variant = std::string("Item_Cook_C_17_") + effect;
    // Once a variant has failed, use the base actor's live capture.
    const Known *icon = about(variant.c_str());
    return icon && icon->cell < 0 ? it.actor : variant;
}

static bool metadata_ready(const char *actor) {
    const Known *k = about(actor);
    return k && k->metadata_ready;
}

static void queue_missing(const Item &it, int tab, std::vector<Read> &missing, std::unordered_set<std::string> &seen) {
    for (const char *actor : {it.actor, it.part}) {
        if (!*actor || metadata_ready(actor)) continue;
        if (seen.insert(actor).second) missing.push_back({actor, {}, {}, false, {}});
        else for (Read &r : missing)
            if (r.actor == actor) { r.icon_only = false; break; }
    }
    std::string icon = icon_actor(it, tab);
    if (icon != it.actor && !about(icon.c_str()) && seen.insert(icon).second)
        missing.push_back({std::move(icon), {}, {}, true, {}});
}

static bool item_ready(const Item &it, int tab) {
    return metadata_ready(it.actor) && (!*it.part || metadata_ready(it.part)) && about(icon_actor(it, tab).c_str());
}
static const Known &about_or(const char *actor) {
    static const Known empty = [] {
        Known k{};
        k.data.power = k.data.life = k.data.price = -1;
        k.data.fuse_times = 1;
        k.cell = -1;
        return k;
    }();
    const Known *k = about(actor);
    return k ? *k : empty;
}
static bool gear(void) { return v.tab <= ITEM_WEAPON; }

// The kind an item stands with, by its actor's name: Item_Fruit_A and Item_Fruit_B are of one.
static std::string kind(const Item &it) {
    const std::string name = it.actor;
    const size_t first = name.find('_'), second = first == std::string::npos ? first : name.find('_', first + 1);
    return name.substr(0, second);
}

static uint64_t unknown_since;   // the game's cursor was nowhere yet when the tab came up; 0 once it is known or led
static void go(int to) {
    unknown_since = 0;
    if (!v.pouch.count) return;
    v.at = std::clamp(to, 0, v.pouch.count - 1);
    inv_items_point(v.pouch.item[v.at].slot);
}
static void go_kind(int by) {
    const int n = v.pouch.count;
    if (!n) return;
    int i = v.at;
    const std::string here = kind(v.pouch.item[i]);
    if (by > 0) {
        while (i < n && kind(v.pouch.item[i]) == here) i++;
        go(i == n ? 0 : i);
        return;
    }
    const auto start = [&](int k) {
        while (k > 0 && kind(v.pouch.item[k - 1]) == kind(v.pouch.item[k])) k--;
        return k;
    };
    const int first = start(i);
    go(first < i ? first : start(first ? first - 1 : n - 1));
}

// ---- what can be done with the item: the game's window, in our picture

static struct {
    InvChoices is;
    bool open;
    float in, mark;            // how far it has come in; the row the white bar is on
} window;

enum { HIT_CHOICE = 9000, HIT_ITEM = 10000 };   // plus its index
static const float ROW = 44;
static void draw_choices(float x, float y, float dt, bool middle) {   // x: its left side, or its middle; y: its middle
    const InvChoices &c = window.is;
    const auto confirm_prompt = resolve_prompt("A");
    const float badge_w = badge_width(confirm_prompt, 24.f);
    float w = 232;
    for (int i = 0; i < c.count; i++) w = fmaxf(w, wide(c.choice[i].text, 21, true) + 60 + badge_w);
    std::vector<std::string> lines;
    for (const char *p = c.ask; *p;) {
        const char *end = strchr(p, '\n');
        lines.emplace_back(p, end ? (size_t)(end - p) : strlen(p));
        w = fmaxf(w, wide(lines.back().c_str(), 19) + 44);
        p = end ? end + 1 : p + lines.back().size();
    }
    w = fminf(w, 560);
    const float top = lines.empty() ? 10 : 24 + 25 * lines.size(), h = top + ROW * c.count + 10;
    if (middle) x -= w / 2;
    y = std::clamp(y - h / 2, 100.f, 650 - h);
    window.in = fminf(1, window.in + dt / .06f);
    if (c.at >= 0) window.mark = window.mark < 0 ? (float)c.at : window.mark + ((float)c.at - window.mark) * (1 - expf(-dt / .03f));
    const float was = A, k = window.in * (2 - window.in);
    A *= k, x -= (1 - k) * 14;
    dl->AddRectFilled(at(x, y), at(x + w, y + h), color(NIGHT, .86f), 12 * S);
    for (size_t i = 0; i < lines.size(); i++) say(x + 22, y + 32 + 25 * i, 19, INK, lines[i].c_str(), false, 0, w - 44);
    if (c.at >= 0) {
        const float r = y + top + window.mark * ROW;
        dl->AddRectFilled(at(x + 10, r + 1), at(x + w - 10, r + ROW - 1), color(INK), 7 * S);
    }
    for (int i = 0; i < c.count; i++) {
        const float r = y + top + i * ROW, mid = r + ROW / 2;
        const bool on = fabsf(window.mark - i) < .5f && c.at >= 0;
        say(x + 26, mid + 7.5f, 21, on ? NIGHT : c.choice[i].enabled ? INK : LOW, c.choice[i].text, on, 0, w - 58 - badge_w);
        if (on) draw_badge(x + w - 20 - badge_w, mid + 6.f, confirm_prompt, NIGHT, INK, 24.f);
        hits.push_back({at(x + 10, r), at(x + w - 10, r + ROW), 0, 0, HIT_CHOICE + i});
    }
    A = was;
}

// ---- items taken in the hand: Link stands where the large picture was, with what he holds. The game hides him on the
// Zonai tab, so the device in hand stays there.

static void picture(const char *actor, float x, float y, float size, float a);
static InvHold holding;
static float held_in;          // 0 the large picture, 1 Link
static HeldItems held;

static void follow_hold(void) {
    inv_items_hold(&holding);
    const Item *now = v.pouch.count ? &v.pouch.item[v.at] : nullptr;   // the game's cursor is the one that took it
    for (int i = 0, slot = inv_items_cursor(); i < v.pouch.count; i++)
        if (v.pouch.item[i].slot == slot) now = &v.pouch.item[i];
    held.follow(holding.on, holding.count, now ? now->actor : "", !v.still);
}
static int held_of(const char *actor) { return held.of(actor); }
static bool can_put_back(const Item &it) { return !holding.count || held_of(it.actor) || held_of(""); }

// The count with what he holds below it, and the item in hand at his feet where he stands.
static void draw_hold(const Item &it) {
    const float was = A, x = 1050;
    A *= held_in;
    char number[32];
    snprintf(number, sizeof number, "%d / %d", holding.count, holding.most);
    const float title = wide(holding.title, 21), all = title + 10 + wide(number, 27, true), each = fminf(38, 330.f / std::max(holding.most, 1));
    // Keep the held materials and their count below the search field.
    say(x - all / 2, 109, 21, INK, holding.title);
    say(x - all / 2 + title + 10, 110, 27, INK, number, true);
    for (int i = 0; i < holding.most && i < 40; i++) {
        const float at_x = x + (i - (holding.most - 1) / 2.f) * each;
        if (i < (int)held.names.size() && !held.names[i].empty()) picture(held.names[i].c_str(), at_x, 141, each * .95f, 1);
        else if (i < (int)held.names.size()) dl->AddCircleFilled(at(at_x, 141), 5 * S, color(INK));
        else dl->AddCircle(at(at_x, 141), 4.4f * S, color(INK, .5f), 0, 1.4f * S);
    }
    if (v.tab != ITEM_ZONAI) say(x, 664, 27, INK, about_or(it.actor).data.name, true, .5f, 400);
    A = was;
}

static float others(void) { return 1 - .6f * window.in; }   // how much light the other items keep

static const int COLUMNS = 8;
static void act(int what) {
    const int n = v.pouch.count, line = gear() ? 1 : COLUMNS;
    if (!n) return;
    switch (what) {
    case ARMOR_ACT_WEAR:
        if (!v.pouch.item[v.at].ability) inv_items_confirm();
        break;
    case ARMOR_ACT_LEFT: go(v.at ? v.at - 1 : n - 1); break;
    case ARMOR_ACT_RIGHT: go(v.at + 1 < n ? v.at + 1 : 0); break;
    case ARMOR_ACT_UP:
        if (v.at >= line) go(v.at - line);
        else go(gear() ? n - 1 : (n - 1) / line * line + v.at);   // from the top to the bottom
        break;
    case ARMOR_ACT_DOWN:
        if (v.at + line < n) go(v.at + line);
        else go(v.at / line < (n - 1) / line ? n - 1 : v.at % line);
        break;
    case ARMOR_ACT_KIND_BACK: go_kind(-1); break;
    case ARMOR_ACT_KIND_ON: go_kind(1); break;
    }
}

// A Zonai device in its capsule is kept under the capsule's name; the device itself has its own, mostly without that word.
static void take_out(Item &it) {
    static const struct { const char *in, *out; } other[] = {{"SpObj_CookSet_Capsule_A_01", "SpObj_CookSetOnFire_A_01"},
        {"SpObj_LiftableWaterPump_Capsule_A_01", "SpObj_WaterPump_A_01"}, {"SpObj_FastWheel_Capsule_B_01", "SpObj_SwitchWheel_B_01"},
        {"SpObj_ElectricBoxGenerator_Capsule_A_01", "SpObj_ElectricBoxGenerator"}};
    std::string name = it.actor;
    if (const size_t cut = name.find("_Capsule"); cut != std::string::npos) name.erase(cut, 8);
    for (const auto &o : other)
        if (!strcmp(it.actor, o.in)) name = o.out;
    snprintf(it.part, sizeof it.part, "%s", name.c_str());
}

// Follows the pouch; reads missing items in pouch-order batches so the first screenful appears right away.
static bool follow(int tab, const char *query) {
    if (job.load(std::memory_order_acquire) == 2) take_in(), job.store(0);
    static ItemPouch latest;
    if (!item_pouch_snapshot(tab, &latest)) return v.have && v.tab == tab;
    for (int i = 0; tab == ITEM_ZONAI && i < latest.count; i++) take_out(latest.item[i]);
    const bool need_anim = tab == ITEM_KEY && !anim_loaded;
    if (!job.load()) {
        std::vector<Read> missing;
        std::unordered_set<std::string> seen;
        for (int i = 0; i < latest.count && missing.size() < 40; i++)
            queue_missing(latest.item[i], tab, missing, seen);
        if (!missing.empty() || need_anim) {
            reading = std::move(missing);
            anim_want = need_anim;
            job.store(1);
            if (!plat_thread_spawn(read, nullptr, "item screen", 0)) read(nullptr);
        }
    }
    const int wait_n = std::min(latest.count, 40);
    if (need_anim) return v.have && v.tab == tab;
    for (int i = 0; i < wait_n; i++)   // show once the first screenful is ready; off-screen batches finish in the background
        if (!item_ready(latest.item[i], tab)) return v.have && v.tab == tab;
    const bool first = !v.have || v.tab != tab;
    const int cursor = inv_items_cursor();
    const bool changed = v.query != query, filtering = *query || changed;
    // Filtering the snapshot after queuing the missing names lets offscreen items join a live search.
    // Run this once on clear too, to find the selected slot in the full list.
    if (filtering) {
        const int before = item_search::slot(v.pouch, v.at);
        v.query = query;
        v.loading_names = false;
        v.at = item_search::filter(latest, v.query, before >= 0 ? before : cursor, [](const char *actor) {
            const Known *k = about(actor);
            if (!k) v.loading_names = true;
            return k ? k->data.name : "";
        });
        const int slot = item_search::slot(latest, v.at);
        if (changed || slot != before || latest.count != v.pouch.count) {
            v.still = true;
            hits.clear();   // the previous frame's cells may now refer to different items
        }
        unknown_since = 0;
        inv_items_point(slot);
    }
    v.pouch = latest, v.tab = tab, v.have = true;
    v.focus.resize(latest.count, 0);
    if (filtering) return true;
    if (first || (unknown_since && cursor >= 0)) {   // where the game's cursor is, as soon as that is known
        v.at = 0, v.still = true, unknown_since = cursor < 0 ? plat_now_ns() : 0;
        for (int i = 0; i < latest.count; i++)
            if (latest.item[i].slot == cursor) v.at = i;
    }
    if (unknown_since && plat_now_ns() - unknown_since > 80000000ull) go(v.at);   // the inventory opened on this tab: the game waits for the first press
    if (v.at >= latest.count) go(latest.count - 1);
    v.at = std::max(v.at, 0);
    if (!unknown_since) inv_items_point(item_search::slot(latest, v.at));
    return true;
}

// ---- what is said about an item

static Sign sign_for(const char *word) {
    static const struct { const char *word; Sign sign; } signs[] = {
        {"AttackUpPlus", game_art::SIGN_ATTACK_MORE}, {"DurabilityUp", game_art::SIGN_DURABLE}, {"DurabilityUpPlus", game_art::SIGN_DURABLE_MORE},
        {"FinishBlow", game_art::SIGN_CHARGE}, {"LongThrow", game_art::SIGN_THROW}, {"RapidFire", game_art::SIGN_ARROW_FAST},
        {"ThreeWayZoom", game_art::SIGN_ARROWS_THREE}, {"FiveWay", game_art::SIGN_ARROWS_FIVE}, {"GuardUp", game_art::SIGN_GUARD},
        {"GuardUpPlus", game_art::SIGN_GUARD_MORE}, {"DefenseUp", game_art::SIGN_GUARD}, {"LifeRecover", game_art::SIGN_HEART},
        {"LifeMaxUp", game_art::SIGN_HEART}, {"LifeRepair", game_art::SIGN_REPAIR}, {"StaminaRecover", game_art::SIGN_STAMINA},
        {"ExStaminaMaxUp", game_art::SIGN_STAMINA_MORE}, {"AllSpeed", game_art::SIGN_SPEED}, {"MiasmaGuard", game_art::SIGN_GLOOM_GUARD}};
    for (auto &s : signs)
        if (!strcmp(s.word, word)) return s.sign;
    return armor_screen::sign_of(word);
}

// Stamina as the game draws it: a ring for each wheel, filled anticlockwise from the top. x is the left edge; returns the width.
static float stamina_wheels(float wheels, float x, float y, float size, bool draw) {
    const int rings = (int)ceilf(wheels - .001f);
    const float r = size * .42f, step = size * 1.15f, top = -1.5707963f;
    for (int i = 0; draw && i < rings; i++) {
        const ImVec2 middle = at(x + step * i + step / 2, y);
        const float part = std::clamp(wheels - i, 0.f, 1.f);
        dl->AddCircle(middle, r * S, color(INK, .28f), 32, size * .2f * S);
        dl->PathArcTo(middle, r * S, top - part * 6.2831853f, top, 32);
        dl->PathStroke(color(INK), 0, size * .2f * S);
    }
    return step * rings;
}

// A sign with its words; the words alone where the game has no sign, the sign alone without words. Stamina adds its wheels.
struct Fact { Sign sign; std::string text; unsigned rgb; float wheels = 0; };
static float facts(const std::vector<Fact> &all, float x, float y, float size, bool draw) {
    const float from = x;
    for (const Fact &f : all) {
        const bool has = f.sign != game_art::SIGN_NONE && game_art::has(f.sign);
        if (has && draw) sign(f.sign, x + size * .55f, y - size * .36f, size * 1.75f, f.rgb == GOLD ? GOLD : INK);
        if (has) x += size * 1.35f;
        if (!f.text.empty()) x += draw ? say(x, y, size, f.rgb, f.text.c_str()) : wide(f.text.c_str(), size);
        if (f.wheels > 0) x += size * .4f, x += stamina_wheels(f.wheels, x, y - size * .36f, size, draw);
        x += size;
    }
    return x - from - (all.empty() ? 0 : size);
}
static std::string hearts_text(int quarters) {
    static const char *const part[] = {"", "\xc2\xbc", "\xc2\xbd", "\xc2\xbe"};
    const int whole = quarters / 4;
    return (whole || quarters % 4 == 0 ? std::to_string(whole) : "") + part[quarters % 4];
}
static std::string clock_text(int seconds) {
    char buf[16];
    snprintf(buf, sizeof buf, "%d:%02d", seconds / 60, seconds % 60);
    return buf;
}
static std::string effect_text(const char *word) {
    char buf[64];
    return armor_fx_text(word, buf, sizeof buf);
}

static std::vector<Fact> gear_facts(const Item &it, const char *bonus, const ItemData *part, int attached) {
    std::vector<Fact> all;
    if (*bonus) {
        const Sign s = sign_for(bonus);
        const bool number = !strncmp(bonus, "AttackUp", 8) || !strncmp(bonus, "GuardUp", 7) || !strncmp(bonus, "Durability", 10);
        all.push_back({s, number ? "+" + std::to_string(it.bonus_value) : s == game_art::SIGN_NONE ? effect_text(bonus) : "", INK});
    }
    if (part) {
        std::string name = part->name;
        if (part->fuse_power > 0 && v.tab == ITEM_WEAPON) name += " +" + std::to_string(attached);
        all.push_back({game_art::SIGN_NONE, name, DIM});
    }
    return all;
}
static std::vector<Fact> food_facts(const Item &it) {
    std::vector<Fact> all;
    const ItemData &d = about_or(it.actor).data;
    const bool dish = v.tab == ITEM_FOOD;
    const int hearts = dish && it.hearts >= 0 ? it.hearts : d.hearts, price = dish && it.price >= 0 ? it.price : d.price;
    const char *effect = dish ? item_word(it.bonus) : d.effect;
    if (hearts > 0) all.push_back({game_art::SIGN_HEART, hearts >= 120 ? item_text("Pa_Info_00-Pa_FoodParam_00-T_MaxText_00") : hearts_text(hearts), DIM});
    if (*effect && strcmp(effect, "LifeRecover")) {
        const int level = dish ? it.bonus_value : d.effect_level;
        std::string text = effect_text(effect);
        const FoodAmount amount = food_amount(effect, level);
        if (amount.quarters > 0) text += " +" + hearts_text(amount.quarters);
        if (!food_effect_is_amount(effect)) {   // a dish keeps a time for the others too, which means nothing there
            if (level > 1 && level < 4) text += " " + std::to_string(level);
            if (dish && it.seconds > 0) text += "  " + clock_text(it.seconds);
        }
        all.push_back({sign_for(effect), text, DIM, dish ? amount.wheels : 0});   // cooking changes the stamina of a material, not its hearts
    }
    if (!dish && d.fuse_power > 1) all.push_back({game_art::SIGN_ATTACK, std::string(item_text("14000")) + " " + std::to_string(d.fuse_power), DIM});
    if (price > 0) all.push_back({game_art::SIGN_RUPEE, std::to_string(price), DIM});
    return all;
}

// ---- the drawing

static VkDescriptorSet pictures;
static void picture_of(int cell, float x, float y, float size, float a) {
    if (!pictures || cell < 0) return;
    const int rows = (int)(icons.size() / 4 / ((size_t)CELL * CELL * ACROSS));
    const float edge = .5f / CELL, u = (float)(cell % ACROSS), w = (float)(cell / ACROSS);
    dl->AddImage((ImTextureID)pictures, at(x - size / 2, y - size / 2), at(x + size / 2, y + size / 2), ImVec2((u + edge) / ACROSS, (w + edge) / rows),
                 ImVec2((u + 1 - edge) / ACROSS, (w + 1 - edge) / rows), IM_COL32(255, 255, 255, (int)(255 * std::clamp(a * A, 0.f, 1.f))));
}

static const float TOP = 98, BOTTOM = 648;

// The page's color behind the list, running out toward Link.
static void side_shade(float w, float a) {
    const float x = X0 + w * S, h = Y0 * 2 + 720 * S, mid = x * .6f;
    const ImU32 c0 = color(NIGHT, .86f * a), c1 = color(NIGHT, .6f * a), c2 = color(NIGHT, 0);
    dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(mid, h), c0, c1, c1, c0);
    dl->AddRectFilledMultiColor(ImVec2(mid, 0), ImVec2(x, h), c1, c2, c2, c1);
}

// Keeps the item in hand in the picture with a neighbour beside it, gliding there.
static void scroll_to(float y0, float y1, float all, float margin, float step) {
    const float room = BOTTOM - TOP, most = fmaxf(0, all - room);
    float to = v.scroll;
    if (y1 + margin - to > room) to = y1 + margin - room;
    if (y0 - margin - to < 0) to = y0 - margin;
    to = std::clamp(to, 0.f, most);
    v.scroll = v.still ? to : mix(v.scroll, to, step);
}
static float edge_alpha(float y0, float y1) {   // items fade where the list leaves its room
    return std::clamp(fminf(1 - (TOP - y0) / 34, 1 - (y1 - BOTTOM) / 34), 0.f, 1.f);
}

// What stands beside the number: a weapon's type in the game's colors, else the tab's own sign.
struct Type { Sign sign; unsigned rgb; };
static Type type_of(const Item &it) {
    if (v.tab != ITEM_WEAPON) return {(Sign)(game_art::SIGN_BOW + v.tab), INK};
    if (!strncmp(it.actor, "Weapon_Lsword", 13)) return {game_art::SIGN_TWO_HANDS, pouch_theme::readable(theme, 0xE0A03C)};
    if (!strncmp(it.actor, "Weapon_Spear", 12)) return {game_art::SIGN_SPEAR, pouch_theme::readable(theme, 0xA99CF5)};
    return {game_art::SIGN_ONE_HAND, pouch_theme::readable(theme, 0x3CBFA6)};
}

static void picture_rot(int cell, float x, float y, float size, float angle, unsigned rgb, float a) {
    if (!pictures || cell < 0 || a <= .005f) return;
    const int rows = (int)(icons.size() / 4 / ((size_t)CELL * CELL * ACROSS));
    const float edge = .5f / CELL, u = (float)(cell % ACROSS), w = (float)(cell / ACROSS);
    const float u0 = (u + edge) / ACROSS, u1 = (u + 1 - edge) / ACROSS, v0 = (w + edge) / rows, v1 = (w + 1 - edge) / rows;
    const float c = cosf(angle), s = sinf(angle), h = size * .5f;
    const auto pt = [&](float dx, float dy) { return at(x + dx * c - dy * s, y + dx * s + dy * c); };
    const ImU32 col = IM_COL32(rgb >> 16, rgb >> 8 & 255, rgb & 255, (int)(255 * std::clamp(a * A, 0.f, 1.f)));
    dl->AddImageQuad((ImTextureID)pictures, pt(-h, -h), pt(h, -h), pt(h, h), pt(-h, h), ImVec2(u0, v0), ImVec2(u1, v0), ImVec2(u1, v1), ImVec2(u0, v1), col);
}

// Travel Medallion, Light of Blessing and Sage's Will are animated layouts in the game's pouch rather than plain static
// icons; draw them from the game's own layout sprites with matching colors and motion.
static bool draw_animated(const char *actor, float x, float y, float size, float a) {
    const float t = (float)(plat_now_ns() % 3600000000000ull) * 1e-9f;
    if (!strcmp(actor, "Obj_WarpDLC") && anim_cell[AT_WARP_CORE] >= 0) {
        const float pulse = .5f + .5f * sinf(t * 2.4f);
        picture_rot(anim_cell[AT_WARP_GLOW], x, y, size * (1.28f + .08f * pulse), 0, 0x0088FF, a * (.72f + .2f * pulse));
        picture_rot(anim_cell[AT_WARP_GLOW], x, y, size * (.95f + .05f * pulse), 0, 0x45D4FF, a * (.55f + .2f * pulse));
        picture_rot(anim_cell[AT_CIRCLE], x, y, size * .66f, 0, 0x062C66, a * .78f);
        picture_rot(anim_cell[AT_WARP_OUT], x, y, size * .96f, t * .28f, 0x38B8FF, a * .95f);
        picture_rot(anim_cell[AT_WARP_TEXT], x, y, size * .96f, -t * .38f, 0x80E4FF, a * .95f);
        picture_rot(anim_cell[AT_WARP_CORE], x, y, size * .96f, t * .15f, 0x5CE0FF, a * .95f);
        picture_rot(anim_cell[AT_WARP_CORE], x, y, size * .96f, t * .15f, 0xFFFFFF, a * (.28f + .18f * pulse));
        picture_rot(anim_cell[AT_WARP_FRAME], x, y, size * (.96f + .04f * pulse), 0, 0x70E6FF, a * .95f);
        picture_rot(anim_cell[AT_WARP_FRAME], x, y, size * (.96f + .04f * pulse), 0, 0xFFFFFF, a * (.22f + .15f * pulse));
        return true;
    }
    if (!strcmp(actor, "Obj_DungeonClearSeal") && anim_cell[AT_SEAL_LETTERS] >= 0) {
        const float pulse = .5f + .5f * sinf(t * 2.0f), sparkle = sinf(t * 3.1f);
        picture_rot(anim_cell[AT_SEAL_GLOW], x, y, size * (1.30f + .08f * pulse), 0, 0xFF7B00, a * (.65f + .18f * pulse));
        picture_rot(anim_cell[AT_CIRCLE], x, y, size * .72f, 0, 0xD89824, a * .92f);
        picture_rot(anim_cell[AT_SEAL_GLOW], x, y, size * .86f, 0, 0xFFE678, a * (.78f + .15f * pulse));
        picture_rot(anim_cell[AT_ENV_GLOW1], x, y, size * .80f, 0, 0xFFFF98, a * .68f);
        picture_rot(anim_cell[AT_FLASH], x, y, size * .66f, t * .45f, 0xFFD452, a * .85f);
        picture_rot(anim_cell[AT_FLASH], x, y, size * .54f, -t * .30f + 1.0f, 0xFFF8BC, a * (.62f + .25f * pulse));
        picture_rot(anim_cell[AT_SEAL_LETTERS], x, y, size * .68f, t * .22f, 0xFFF098, a * .92f);
        picture_rot(anim_cell[AT_SEAL_GLOW], x, y, size * .36f, 0, 0xFFFCE0, a * (.75f + .2f * pulse));
        picture_rot(anim_cell[AT_SEAL_PARTICLES], x, y, size * .96f, t * .18f, 0xFFF099, a * (.45f + .35f * sparkle * sparkle));
        return true;
    }
    if (!strcmp(actor, "Obj_SageWill") && anim_cell[AT_SAGE_DROP] >= 0) {
        const float pulse = .5f + .5f * sinf(t * 1.9f), sparkle = sinf(t * 2.7f);
        picture_rot(anim_cell[AT_SEAL_GLOW], x, y, size * (1.26f + .08f * pulse), 0, 0x008A7E, a * (.62f + .18f * pulse));
        picture_rot(anim_cell[AT_CIRCLE], x, y, size * .72f, 0, 0x083834, a * .92f);
        picture_rot(anim_cell[AT_ENV_GLOW2], x, y, size * .74f, 0, 0x009E88, a * (.65f + .15f * pulse));
        picture_rot(anim_cell[AT_SEAL_GLOW], x, y, size * .68f, 0, 0x00C8AA, a * (.45f + .15f * pulse));
        const float orbit = t * .32f, rad = size * .185f;
        for (int k = 0; k < 5; k++) {
            const float ang = orbit + k * (float)(2.0 * M_PI / 5.0);
            const float px = x + sinf(ang) * rad, py = y - cosf(ang) * rad;
            picture_rot(anim_cell[AT_SAGE_DROP], px, py, size * .42f, ang, 0x00FFD0, a * (.82f + .12f * pulse));
            picture_rot(anim_cell[AT_SAGE_DROP], px, py, size * .34f, ang, 0x00332C, a * .92f);
        }
        picture_rot(anim_cell[AT_ENV_GLOW1], x, y, size * .80f, 0, 0x30FFD0, a * .60f);
        picture_rot(anim_cell[AT_SEAL_PARTICLES], x, y, size * .96f, -t * .16f, 0x80FFE3, a * (.40f + .35f * sparkle * sparkle));
        return true;
    }
    return false;
}

static void picture(const char *actor, float x, float y, float size, float a) {
    if (draw_animated(actor, x, y, size, a)) return;
    const auto own = taken.find(with_part(actor, ""));
    if (own != taken.end()) picture_of(own->second, x, y, size, a);
    else if (const Known *k = about(actor)) picture_of(k->cell, x, y, size, a);
}

static float window_y;   // the middle of the item in hand
static void draw_gear(float step) {
    const int n = v.pouch.count;
    const float low = 70, more = 52;
    scroll_to(v.at * low, v.at * low + low + more, n * low + more, low, step);
    float y = TOP - v.scroll;
    for (int i = 0; i < n; i++) {
        const Item &it = v.pouch.item[i];
        const float f = v.focus[i], h = low + more * f, a = edge_alpha(y, y + h) * (i == v.at ? 1 : others()), mid = y + h / 2;
        y += h;
        if (a <= .01f) continue;
        const float was = A, size = mix(64, 100, f), x = gear_row::left;
        if (window.open && i == v.at) window_y = mid;
        A *= a;
        if (f > .05f) {
            A = was * a * f;
            dl->AddRectFilled(at(44, mid - h * .34f), at(47.5f, mid + h * .34f), color(INK, .9f), 2 * S);
            A = was * a;
        }
        const auto own = taken.find(with_part(it.actor, it.part));
        if (own != taken.end()) picture_of(own->second, 98, mid, size * 1.1f, mix(.92f, 1, f));
        else if (!it.part[0]) picture(it.actor, 98, mid, size, mix(.92f, 1, f));
        if (i == v.pouch.equipped) check(98 - size * .4f, mid + size * .3f, 15);
        const ItemData &item = about_or(it.actor).data;
        const Known *known_part = it.part[0] ? about(it.part) : nullptr;
        const ItemData *part = known_part ? &known_part->data : nullptr;
        const char *bonus = item_word(it.bonus);
        const auto power = gear_row::strength(v.tab, item, part, bonus, it.bonus_value);
        // Move the title and total up together so both detail lines can use the full row width.
        const float lift = power.show_base ? 12 * f : 0, name = mid - 14 * f - lift;
        const char *title = it.name[0] ? it.name : item.name;
        const int most = item.life > 0 ? item.life + it.life_more : 0;
        const bool durability = it.life >= 0 && most > 0;
        const std::string count = durability && f > .01f ? std::to_string(it.life) + " / " + std::to_string(most) : "";
        const std::string total = power.total >= 0 ? std::to_string(power.total) : "";
        const auto col = gear_row::columns(f, title, count.c_str(), total.c_str(), wide);
        say(x, name, col.title_size, INK, title, f > .5f);
        const float w = col.bar, bar = name + mix(12, 14, f), thick = mix(4, 6, f);
        if (durability) {
            const float left = std::min((float)it.life / most, 1.f);
            dl->AddRectFilled(at(x, bar), at(x + w, bar + thick), color(LOW, .45f), 3 * S);
            dl->AddRectFilled(at(x, bar), at(x + w * left, bar + thick), color(left > .2f ? INK : pouch_theme::readable(theme, 0xFF8A66)), 3 * S);
            if (f > .5f) {
                A = was * a * (f * 2 - 1);
                say(x + w + gear_row::gap, bar + 8, col.uses_size, DIM, count.c_str());
                A = was * a;
            }
        }
        const std::vector<Fact> about_it = gear_facts(it, bonus, part, power.attached);
        if (f > .5f) {
            A = was * a * (f * 2 - 1);
            const float need = facts(about_it, 0, 0, 18, false);
            facts(about_it, x, name + 46, gear_row::fit(18, need, 376), true);
            if (power.show_base && f > .75f) {
                A = was * a * (f * 4 - 3);
                const std::string line = std::string(item.name) + "  " + std::to_string(power.base);
                say(x, name + 68, gear_row::fit(18, wide(line.c_str(), 18), 376), DIM, line.c_str());
            }
            A = was * a;
        } else if (!about_it.empty() && about_it[0].sign != game_art::SIGN_NONE) {
            sign(about_it[0].sign, x + w + 22, bar + 1, 30, INK, .85f * (1 - f * 2));
        }
        if (!total.empty()) {
            say(gear_row::right, mid + mix(9, 14, f) - lift, col.strength_size, INK, total.c_str(), true, 1);
            const Type t = type_of(it);
            sign(t.sign, 556, mid + 1 - lift, mix(24, 32, f), t.rgb);
        }
        A = was;
        hits.push_back({at(40, mid - h / 2), at(574, mid + h / 2), 0, 0, HIT_ITEM + i});
    }
}

static void draw_grid(float step) {
    const int n = v.pouch.count, lines = (n + COLUMNS - 1) / COLUMNS;
    const float high = 94, line = (float)(v.at / COLUMNS);
    scroll_to(line * high, (line + 1) * high, lines * high, high * .5f, step);
    for (int pass = 0; pass < 2; pass++)   // the one in hand is larger and goes on top
        for (int i = 0; i < n; i++) {
            const Item &it = v.pouch.item[i];
            const float f = v.focus[i], x = 88 + i % COLUMNS * 92.f, y0 = TOP + i / COLUMNS * high - v.scroll, y = y0 + 44, a = edge_alpha(y0, y0 + high) * (i == v.at ? 1 : others());
            if (a <= .01f || (f > .5f) != (pass == 1)) continue;
            const float was = A;
            A *= a * f;
            if (f > .05f) brackets(x, y, 44, 44, 11);
            A = was * a;
            picture(icon_actor(it, v.tab).c_str(), x, y, mix(74, 98, f), 1);
            if (it.count > 1 || v.tab == ITEM_MATERIAL || v.tab == ITEM_ZONAI || (v.tab == ITEM_KEY && !it.ability && it.count >= 1)) {
                const std::string count = std::to_string(it.count - held_of(it.actor));
                for (int k = 0; k < 4; k++) say(x + 42 + (k & 1 ? 1.4f : -1.4f), y + 38 + (k & 2 ? 1.4f : -1.4f), 17, NIGHT, count.c_str(), f > .5f, 1);
                say(x + 42, y + 38, 17, INK, count.c_str(), f > .5f, 1);
            } else if (v.tab == ITEM_FOOD) {
                const char *effect = item_word(it.bonus);
                if (const Sign s = *effect ? sign_for(effect) : game_art::SIGN_NONE; s != game_art::SIGN_NONE) sign(s, x + 30, y + 28, 32, INK);
            }
            A = was;
            hits.push_back({at(x - 46, y0), at(x + 46, y0 + high), 0, 0, HIT_ITEM + i});
        }
}

// Words around a middle, as many to a line as there is room for. Chinese and Japanese may break after any sign.
static int paragraph(float x, float y, float size, float room, const char *text, bool draw = true) {   // returns its lines
    std::string line, word;
    int lines = 0;
    const auto out = [&] {
        while (!line.empty() && line.back() == ' ') line.pop_back();
        if (!line.empty()) {
            if (draw) say(x, y, size, DIM, line.c_str(), false, .5f);
            y += size * 1.35f, lines++;
        }
        line.clear();
    };
    const auto add = [&] {
        if (!line.empty() && wide((line + word).c_str(), size) > room) out();
        line += word, word.clear();
    };
    for (const char *p = text; *p;) {
        const unsigned char c = (unsigned char)*p;
        const int n = c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
        for (int i = 0; i < n && *p; i++) word += *p++;
        if (c == ' ' || (n == 3 && c >= 0xe3 && c < 0xea)) add();   // 0xe3 to 0xe9: U+3000 to U+9FFF
    }
    add(), out();
    return lines;
}
static struct { char name[96], words[512]; } panel;   // of the item in hand

// The one in hand, large, with what it is good for.
static void draw_large(void) {
    const Item &it = v.pouch.item[v.at];
    const float k = window.in, up = 150 * k;   // it makes room for the choices below it
    const char *actor = v.tab == ITEM_ZONAI ? it.part : it.actor;
    const bool has3d = inv_item3d_supported() && about_or(actor).data.has_model && !inv_item3d_failed(actor);
    inv_item3d_want(has3d ? actor : "");
    if (!has3d) picture(v.tab == ITEM_ZONAI ? actor : icon_actor(it, v.tab).c_str(), 1030, 322 - 92 * k, mix(290, 210, k), 1);
    if (v.tab >= ITEM_ZONAI) {   // what the game says about it
        const char *known_name = about_or(it.actor).data.name;
        bool said = inv_items_about(it.slot, panel.name, panel.words);
        if (said && v.tab == ITEM_ZONAI && *known_name && strcmp(panel.name, known_name)) said = false;
        say(1030, 530 - up - 34 * k, 34, INK, said && *panel.name ? panel.name : known_name, true, .5f, 420);
        const float was = A;
        A *= 1 - k;
        if (said) paragraph(1030, 562, 18, 400, panel.words);
        A = was;
        return;
    }
    const char *name = about_or(it.actor).data.name;
    say(1030, 516 - up - 10 * k, 34, INK, name, true, .5f, 420);
    const std::vector<Fact> all = food_facts(it);
    const float need = facts(all, 0, 0, 19, false), size = need > 440 ? 19 * 440 / need : 19;
    facts(all, 1030 - need * size / 19 / 2, 550 - up - 8 * k, size, true);
    // The game's panel can still be on the item before; a meal's name there has its effect added, so only its place counts.
    if (!inv_items_about(it.slot, panel.name, panel.words) || (v.tab == ITEM_MATERIAL && strcmp(panel.name, name))) return;
    const float was = A, words = paragraph(0, 0, 18, 420, panel.words, false) > 4 ? 15.5f : 18;   // the keys stand below
    A *= 1 - k;
    paragraph(1030, all.empty() ? 550 : 584, words, 420, panel.words);
    A = was;
}

static const char *use_of(const Item *it) {   // the first choice of the game's window, in its words
    if (gear()) return item_text(it && v.pouch.equipped == v.at ? "1002" : "1001");
    if (v.tab == ITEM_MATERIAL || v.tab >= ITEM_ZONAI) return item_text("guide 1001");   // not everything can be eaten, which comes first
    return item_text(it && !strncmp(it->actor, "Item_Cook_C_", 12) ? "1005" : "1006");
}

// The space to the right of the tabs is outside both the grid and the game's sort window.
static void draw_search(bool typing) {
    const bool active = typing || !v.query.empty();
    const float clear_w = badge_width(resolve_prompt("B"));
    const float end = active ? fminf(1190.f, 1232.f - clear_w - 10.f) : 1232.f;
    dl->AddRectFilled(at(966, 29), at(end, 69), color(NIGHT, .85f), 8 * S);
    dl->AddRect(at(966, 29), at(end, 69), color(typing ? GOLD : DIM, typing ? 1 : .55f), 8 * S);
    hits.push_back({at(966, 29), at(end, 69), 0, 0, ARMOR_ACT_FIND});
    if (active) {
        std::string text = v.query + (typing ? "_" : "");
        const float text_room = fmaxf(60.f, end - 988.f);
        while (text.size() > 1 && wide(text.c_str(), 19) > text_room) text.erase(0, 1);
        say(978, 57, 19, typing ? GOLD : INK, text.c_str());
        key(end + 10.f, 56, "B", "", ARMOR_ACT_BACK);
    } else {
        say(978, 57, 19, DIM, menu_text(UI_MENU_POUCH_FIND), false, 0, 156);
        key(1152, 56, "Ctrl+F", "", ARMOR_ACT_FIND);
    }
}

static void draw_keys(const Item *it) {
    float x = 48;
    if (window.open) {   // the window has the pad
        x = key(x, 700, "A", item_text("guide 1001"), 0);
        key(x, 700, "B", item_text("guide 1000"), 0);
        return;
    }
    if (holding.on && it) {
        const float was = A;
        A = was * (holding.count < holding.most ? 1 : .4f), x = key(x, 700, "A", item_text("HaveNum_00"), ARMOR_ACT_WEAR);
        A = was * (can_put_back(*it) ? 1 : .4f), x = key(x, 700, "X", item_text(holding.count ? "HaveNum_01" : "HaveNum_03"), 0);
        A = was, x = key(x, 700, "B", item_text("HaveNum_02"), 0);
        x = key(x, 700, "Y", item_text("guide 1003"), 0);
        return;
    }
    if (it && !it->ability) x = key(x, 700, "A", use_of(it), ARMOR_ACT_WEAR);
    if (it && v.tab == ITEM_FOOD) x = key(x, 700, "X", item_text("guide 1010"), 0);
    if (it) x = key(x, 700, "Y", item_text("guide 1003"), 0);
    if (it && v.tab < ITEM_ZONAI) x = key(x, 700, "ZL", "", ARMOR_ACT_KIND_BACK), x = key(x, 700, "ZR", item_text("Category"), ARMOR_ACT_KIND_ON);
    struct Key { const char *name; UiTextId does; };
    static const Key right[] = {{"RS", UI_MENU_POUCH_TURN}, {"L3", UI_MENU_POUCH_LOOK}, {"R3", UI_MENU_POUCH_GAME}};
    const bool model = !gear() && it && inv_item3d_shown(v.tab == ITEM_ZONAI ? it->part : it->actor) > 0;
    const auto has = [&](int i) { return gear() || i == 2 || (model && !i); };   // Link is out of the picture with the others
    float all = 0;
    for (int i = 0; i < 3; i++) if (has(i)) all = key(all, 700, right[i].name, menu_text(right[i].does), 0, false);
    x = fmaxf(x, 1232 + 30 - all);
    for (int i = 0; i < 3; i++) if (has(i)) x = key(x, 700, right[i].name, menu_text(right[i].does), 0);
}

// ---- the System tab: the game's buttons at the left, what the pad does beside them

static InvSystem pad;
static void cross(float x, float y, const char *which) {   // the arms a line is about are bright
    const bool sides = !strcmp(which, "sides");
    const auto arm = [&](float dx, float dy, bool on) {
        const float r = 4.2f;
        dl->AddRectFilled(at(x + dx - r, y + dy - r), at(x + dx + r, y + dy + r), color(INK, on ? 1 : .32f), 1.5f * S);
    };
    arm(0, 0, false), arm(0, -8.4f, !strcmp(which, "up")), arm(0, 8.4f, !strcmp(which, "down")), arm(-8.4f, 0, sides), arm(8.4f, 0, sides);
}
static void draw_system(float dt) {
    static float mark;
    const InvChoices &c = pad.list;
    const float row = 62, top = 128;
    if (c.count > 0) {
        const float target = (float)std::clamp(c.at, 0, c.count - 1);
        mark = v.still ? target : mark + (target - mark) * (1 - expf(-dt / .03f));
        dl->AddRectFilled(at(40, top + mark * row), at(400, top + mark * row + 50), color(INK), 8 * S);
    }
    for (int i = 0; i < c.count; i++) {
        const float y = top + i * row;
        const bool on = fabsf(mark - i) < .5f;
        const float w = say(62, y + 34, 26, on ? NIGHT : c.choice[i].enabled ? INK : LOW, c.choice[i].text, on, 0, 320);
        if (pad.badge[i][0]) say(62 + w + 14, y + 33, 15, on ? NIGHT : GREEN, pad.badge[i], true);
        hits.push_back({at(40, y), at(400, y + 50), 0, 0, HIT_CHOICE + i});
    }
    say(560, 160, 24, INK, pad.title, true);
    float y[2] = {206, 206};
    for (int i = 0; i < pad.lines; i++) {
        const auto &l = pad.line[i];
        const float x = l.right ? 920 : 560;
        float &at_y = y[l.right];
        float badge_end = x + 40;
        if (*l.key) {
            if (at_y > 206) at_y += 10;
            if (l.key[1] > 'Z' && active_prompts != PROMPTS_PC) cross(x + 20, at_y - 6, l.key);   // "up", "down", "sides"
            else if (!l.key[1] && (*l.key == 'L' || *l.key == 'R')) badge_end = bumper(x, at_y, *l.key == 'R');
            else {
                const auto p = resolve_prompt(l.key);
                const float w = badge_width(p);
                const float bx = w <= 40.f ? x + 20.f - w * .5f : x;
                draw_badge(bx, at_y, p);
                badge_end = bx + w;
            }
        }
        const float text_x = fmaxf(x + 54.f, badge_end + 12.f);
        say(text_x, at_y, 19, *l.key ? INK : DIM, l.text, false, 0, fmaxf(120.f, 290.f - (text_x - (x + 54.f))));
        at_y += 29;
    }
    const float x = key(48, 700, "A", item_text("guide 1001"), 0);
    key(x, 700, "B", item_text("guide 1000"), 0);
    const float all = key(0, 700, "R3", menu_text(UI_MENU_POUCH_GAME), 0, false);
    key(1232 + 30 - all, 700, "R3", menu_text(UI_MENU_POUCH_GAME), 0);
}

static const std::set<unsigned> &all_letters(void) {
    static std::set<unsigned> all;
    static unsigned of = ~0u;
    static std::string lang;
    static uint32_t called;
    uint32_t names = item_hash(window.is.ask) + item_hash(panel.words) + item_hash(panel.name);
    names = names * 31 + pad.lines * 7 + pad.list.count + item_hash(pad.title);
    for (int i = 0; i < window.is.count; i++) names = names * 31 + item_hash(window.is.choice[i].text);
    for (int i = 0; gear() && i < v.pouch.count; i++) names = names * 31 + item_hash(v.pouch.item[i].name);
    if (of == generation && called == names && lang == menu_text_lang()) return all;
    of = generation, called = names, lang = menu_text_lang();
    all.clear();
    for (unsigned c = ' '; c < 127; c++) all.insert(c);
    game_art::letters(all, "\xc2\xbc\xc2\xbd\xc2\xbe");
    for (auto &k : known) game_art::letters(all, k.second.data.name);
    for (int i = 0; i < v.pouch.count; i++) game_art::letters(all, v.pouch.item[i].name);
    game_art::letters(all, pad.title);
    for (int i = 0; i < pad.lines; i++) game_art::letters(all, pad.line[i].text);
    for (int i = 0; i < pad.list.count; i++) game_art::letters(all, pad.list.choice[i].text), game_art::letters(all, pad.badge[i]);
    game_art::letters(all, window.is.ask), game_art::letters(all, panel.words), game_art::letters(all, panel.name);
    for (int i = 0; i < window.is.count; i++) game_art::letters(all, window.is.choice[i].text);
    for (int id = UI_MENU_ARMOR_FX_COLD; id <= UI_MENU_ARMOR_FX_RUPEE; id++) game_art::letters(all, menu_text((UiTextId)id));
    for (UiTextId id : {UI_MENU_POUCH_TURN, UI_MENU_POUCH_LOOK, UI_MENU_POUCH_GAME, UI_MENU_WARDROBE_READ,
                        UI_MENU_POUCH_FIND, UI_MENU_POUCH_NO_MATCH, UI_MENU_POUCH_CLEAR}) game_art::letters(all, menu_text(id));
    for (int i = 1; i <= 8; i++) game_art::letters(all, item_text(("Pa_SlideList_00-Pa_Category_0" + std::to_string(i) + "-T_Text_00").c_str()));
    for (const char *label : {"1000", "1001", "1002", "1003", "1004", "1005", "1006", "1007_00", "1007_01", "1025", "1026", "1027", "2000", "2002", "2005", "2006", "HaveNum_00", "HaveNum_01", "HaveNum_02", "HaveNum_03", "15000", "15001", "guide 1000", "guide 1001", "guide 1003", "guide 1010", "14000", "Category", "Pa_Info_00-Pa_FoodParam_00-T_MaxText_00"}) game_art::letters(all, item_text(label));
    return all;
}

// Preloads all item tabs' data, icons, animated key-item sprites and game font/signs in the background right after a
// save loads, so opening the inventory and switching tabs have zero loading stutter.
void warm(uint32_t width, uint32_t height) {
    if (!cfg_bool("TOTK_ARMOR_BROWSER")) return;
    if (job.load(std::memory_order_acquire) == 2) take_in(), job.store(0);
    if (job.load()) return;
    static uint64_t next_check;
    const uint64_t now = plat_now_ns();
    if (now < next_check) return;
    static ItemPouch snap;
    std::vector<Read> missing;
    std::vector<std::string> want_cache;
    std::unordered_set<std::string> seen;
    int tabs_ready = 0;
    for (int tab = 0; tab < ITEM_TABS; tab++) {
        if (!item_pouch_snapshot(tab, &snap)) continue;
        tabs_ready++;
        for (int i = 0; tab == ITEM_ZONAI && i < snap.count; i++) take_out(snap.item[i]);
        for (int i = 0; i < snap.count && missing.size() < 64; i++)
            queue_missing(snap.item[i], tab, missing, seen);
        for (int i = 0; i < snap.count; i++) {
            const Item &it = snap.item[i];
            const bool dyn = it.part[0] || (tab == ITEM_KEY && (!strcmp(it.actor, "Obj_Battery_Get") || !strcmp(it.actor, "Parasail")));
            if (!dyn) continue;
            const std::string key = with_part(it.actor, it.part);
            if (!taken.count(key) && cache_tried.insert(key).second) want_cache.push_back(key);
        }
    }
    const bool need_anim = tabs_ready > 0 && !anim_loaded;
    if (!missing.empty() || !want_cache.empty() || need_anim) {
        reading = std::move(missing);
        cache_reading.clear();
        for (const std::string &key : want_cache) cache_reading.push_back({key, {}});
        anim_want = need_anim;
        job.store(1);
        if (!plat_thread_spawn(read, nullptr, "item screen", 0)) read(nullptr);
        return;
    }
    if (tabs_ready == ITEM_TABS && width && height) {
        warm_done = true;
        game_art::warm(fminf(width / 1280.f, height / 720.f), all_letters());
        next_check = now + 500000000ull;   // recheck twice a second in case a new save or newly looted items appear
    }
}

bool upload(const MenuTarget *t) {
    if (!warm_done || job.load() || icons.empty()) return false;
    if (!new_icons && menu_texture(MENU_TEX_ITEMS, t, nullptr, 0, 0, false)) return false;
    const uint64_t t0 = plat_now_ns();
    const size_t line = (size_t)CELL * ACROSS;
    const int h = (int)(icons.size() / 4 / line);
    pictures = menu_texture(MENU_TEX_ITEMS, t, icons.data(), (int)line, h, new_icons);
    new_icons = false;
    if (pictures) rt_log("item screen: preloaded GPU texture %dx%d in %.1f ms", (int)line, h, (plat_now_ns() - t0) / 1e6);
    return pictures != VK_NULL_HANDLE;
}

void draw(const MenuTarget *t, bool looking) {
    const int tab = inv_items_tab();
    if (tab < 0) return;
    const uint64_t now = plat_now_ns();
    const bool fresh = v.opened != inv_armor_opened() || v.tab != tab;
    const float dt = fresh ? 0 : fminf(.1f, (now - v.seen) * 1e-9f);
    v.seen = now;
    if (fresh) {
        v.opened = inv_armor_opened(), v.appeared = now;
        v.have = false, v.tab = tab, v.pouch.count = 0, v.still = true;
        v.query.clear();
        hits.clear();
        v.focus.clear();
        while (inv_armor_action()) {}
    }
    S = fminf(t->width / 1280.f, t->height / 720.f);
    X0 = (t->width - 1280 * S) * .5f, Y0 = (t->height - 720 * S) * .5f;
    const bool system = tab == ITEM_SYSTEM;
    if (system) inv_items_system(&pad);
    item_pouch_want(system ? -1 : tab);
    char query[64];
    const bool typing = inv_armor_query(query);
    const bool have = system || follow(tab, query), up = system || inv_items_popup();
    follow_hold();
    if (!up || system || !inv_items_choices(&window.is)) window.open = false, window.in = 0;
    else if (!window.open) window.open = true, window.in = 0, window.mark = (float)window.is.at;
    float cx, cy;
    if (inv_armor_click(&cx, &cy) && have && !looking) {
        const ImVec2 c(cx * t->width, cy * t->height);
        for (size_t i = hits.size(); i-- > 0;) {   // the one drawn last is on top
            const Hit &h = hits[i];
            if (c.x < h.a.x || c.x >= h.b.x || c.y < h.a.y || c.y >= h.b.y) continue;
            if (h.act >= HIT_TAB && h.act < HIT_TAB + 9) {
                if (!inv_items_popup() && !holding.on) inv_item_search_end(), inv_armor_tab_want(h.act - HIT_TAB);
            } else if (up) {
                if (h.act < HIT_CHOICE || h.act >= HIT_ITEM) continue;
                inv_items_choose(h.act - HIT_CHOICE);
            } else if (h.act == ARMOR_ACT_FIND) inv_item_search_begin();
            else if (h.act == ARMOR_ACT_BACK) inv_armor_query_clear();
            else if (h.act >= HIT_ITEM && h.act - HIT_ITEM != v.at) inv_item_search_end(), go(h.act - HIT_ITEM);
            else {
                if (h.act >= HIT_ITEM || h.act == ARMOR_ACT_WEAR) inv_item_search_end();
                act(h.act >= HIT_ITEM ? ARMOR_ACT_WEAR : h.act);
            }
            break;
        }
    }
    while (int what = inv_armor_action())
        if (have && !up) act(what);
    static MaterialScroll scroll;
    const int dir = tab == ITEM_MATERIAL && have && !up && !looking ? inv_material_scroll() : 0;
    const int to = scroll.step(now, dir, v.at, v.pouch.count, COLUMNS);
    if (to != v.at) go(to);
    hits.clear();
    if (looking) return;

    take_pictures();
    dl = inv_draw_list();
    A = inv_alpha(now);
    refresh_prompts();
    start_page(system);
    game_art::wanted(t, S, all_letters());
    const size_t line = (size_t)CELL * ACROSS;
    pictures = menu_texture(MENU_TEX_ITEMS, t, icons.empty() ? nullptr : icons.data(), (int)line, (int)(icons.size() / 4 / line), new_icons);
    new_icons = false;
    shade();
    side_shade(gear() ? 640 : system ? 1500 : 860, 1);
    char label[48];
    snprintf(label, sizeof label, "Pa_SlideList_00-Pa_Category_0%d-T_Text_00", tab + 1);
    say(48, 62, 34, INK, item_text(label), true, 0, 270);
    tabs(tab + 1, !window.open && !holding.on);
    if (!up) draw_search(typing);
    const Item *it = have && v.pouch.count ? &v.pouch.item[v.at] : nullptr;
    if (system) draw_system(dt);
    else if (!up || window.open) draw_keys(it);
    held_in += ((holding.on ? 1.f : 0.f) - held_in) * (1 - expf(-dt / .045f));
    if (!have && now - v.appeared > 300000000ull) say(640, 640, 20, INK, menu_text(UI_MENU_WARDROBE_READ), false, .5f);
    if (!it) {
        if (have && !system && !v.query.empty()) {
            say(48, 158, 25, DIM, menu_text(v.loading_names ? UI_MENU_WARDROBE_READ : UI_MENU_POUCH_NO_MATCH));
            key(48, 206, "B", menu_text(UI_MENU_POUCH_CLEAR), ARMOR_ACT_BACK);
        }
        inv_item3d_want("");
        v.still = v.still && !system;
        return;
    }
    const float step = 1 - expf(-dt / .045f);
    for (int i = 0; i < v.pouch.count; i++) v.focus[i] = v.still ? i == v.at : v.focus[i] + ((i == v.at) - v.focus[i]) * step;
    if (gear()) draw_gear(step);
    else {
        draw_grid(step);
        const float was = A;
        const float large = v.tab == ITEM_ZONAI ? 1 : 1 - held_in;
        A *= large;
        if (large > .02f) draw_large();
        A = was;
        if (holding.on && held_in > .02f) draw_hold(*it);
    }
    if (window.open) draw_choices(gear() ? 600 : 1030, gear() ? window_y : 536, dt, !gear());
    v.still = false;
}

}   // namespace item_screen
