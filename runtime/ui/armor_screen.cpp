// The armor tab of the game's inventory, drawn anew: Link stands in the middle and wears what the player flips to, and
// beside him his other pieces wait at the height they are worn, head, body and legs. The game's inventory runs on under
// it with its panels out of the picture (inv_cam.c), which also keeps the pad away from the grid; the pieces go on for
// show through armor_preview.c and for good through armor_sets.c. Letters and signs are the game's own (game_art.cpp).
#include "ui/armor_screen.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include <atomic>
#include <set>

#include "imgui.h"
#include "ui/armor_rows.h"
#include "ui/game_art.h"
#include "ui/menu_bg.h"
#include "ui/pouch_draw.h"

extern "C" {
#include "armor_preview.h"
#include "cfg.h"
#include "inv_cam.h"
#include "inv_pose.h"
#include "item_pouch.h"
#include "platform/platform.h"
#include "ui_text.h"
void menu_toast(int text, int ms);
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
}

namespace armor_screen {

using armor_rows::Names;
using armor_rows::Outfit;
using game_art::Sign;
using namespace pouch_draw;

// ---- the pouch

Stock stock;
static Stock incoming;
static std::atomic<int> job;   // 1 the worker reads, 2 `incoming` is ready
static bool stocked, new_icons;
static unsigned generation, known_effects;    // of the stock

static int part_of(int i) { return stock.pieces[i].slot_tag - 1; }   // -1: a piece without a verified part stays in the grid

// Heads and bodies end in a cut at the picture's edge; they fade out instead.
static void fade(unsigned char *at, int pitch, int cell) {
    const float from = cell * .726f, over = cell * .274f;
    for (int y = (int)ceilf(from); y < cell; y++) {
        const float a = powf(fmaxf(0, 1 - (y - from) / over), 1.3f);
        for (int x = 0; x < cell; x++) at[y * pitch + x * 4 + 3] = (unsigned char)(at[y * pitch + x * 4 + 3] * a);
    }
}

static void read(void *) {
    Stock &s = incoming;
    const uint64_t t0 = plat_now_ns();
    const int n = s.pouch.count, pitch = s.across * s.cell * 4;
    s.pieces.assign(n, ArmorPiece{});
    s.has_icon.assign(n, 0);
    s.search.assign(n, "");
    s.icons.assign((size_t)pitch * s.cell * ((n + s.across - 1) / s.across), 0);
    int icons = 0, kept = 0;
    for (int i = 0; i < n; i++) {
        armor_piece(s.pouch.actor[i], &s.pieces[i]);
        unsigned char *at = s.icons.data() + (size_t)(i / s.across) * s.cell * pitch + i % s.across * s.cell * 4;
        int old = -1;   // the stock on screen is only read here, and changes hands once this is done
        for (int k = 0; stock.cell == s.cell && k < stock.pouch.count && old < 0; k++)
            if (stock.has_icon[k] && !strcmp(stock.pouch.actor[k], s.pouch.actor[i])) old = k;
        if (old >= 0) {
            const unsigned char *from = stock.icons.data() + (size_t)(old / stock.across) * s.cell * pitch + old % stock.across * s.cell * 4;
            for (int y = 0; y < s.cell; y++) memcpy(at + (size_t)y * pitch, from + (size_t)y * pitch, s.cell * 4);
            s.has_icon[i] = 1, kept++;
        } else if ((s.has_icon[i] = (char)armor_icon(s.pouch.actor[i], at, pitch, s.cell)) && s.pieces[i].slot_tag - 1 != ARMOR_LOWER) {
            fade(at, pitch, s.cell);
        }
        icons += s.has_icon[i];
    }
    s.groups = wardrobe::group(s.pouch, s.pieces.data());
    for (auto &g : s.groups) {
        for (int i : g.items) {
            const ArmorPiece &pc = s.pieces[i];
            s.search[i] = std::string(pc.name) + " " + g.title + " " + pc.series;
            for (int j = 0; j < pc.nfx; j++) {
                char buf[64];
                const std::string effect = armor_fx_text(pc.fx[j], buf, sizeof buf);
                g.search += " " + effect, s.search[i] += " " + effect;
            }
            s.search[i] = wardrobe::fold(s.search[i]);
        }
        g.search = wardrobe::fold(g.search);
    }
    rt_log("armor screen: %d pieces in %zu series, %d of %d pictures at %d px (%d kept), %.0f ms", n, s.groups.size(), icons, n,
           s.cell, kept, (plat_now_ns() - t0) / 1e6);
    job.store(2, std::memory_order_release);
}

static const std::set<unsigned> &all_letters(void);

bool ready(uint32_t width, uint32_t height) {
    if (!cfg_bool("TOTK_ARMOR_BROWSER") && !cfg_bool("TOTK_ARMOR_LOOK")) return false;
    static uint64_t asked;
    const uint64_t now = plat_now_ns();
    if (now - asked > 2000000000ull) armor_sets_refresh(), asked = now;
    static ArmorPouch latest;
    if (job.load(std::memory_order_acquire) == 2) {
        std::swap(stock, incoming);
        incoming = Stock{};
        stocked = new_icons = true, generation++;
        job.store(0);
    }
    if (!armor_pouch_snapshot(&latest)) return false;
    if (!job.load() && (!stocked || latest.capacity != stock.pouch.capacity || latest.count != stock.pouch.count ||
                        memcmp(latest.actor, stock.pouch.actor, latest.count * ARMOR_ACTOR) ||
                        memcmp(latest.entry, stock.pouch.entry, latest.count * sizeof *latest.entry))) {
        incoming.pouch = latest;
        // as sharp as the largest place on the screen needs, while the texture stays within about 50 MB
        const float need = 134 * fminf(width / 1280.f, height / 720.f);
        incoming.cell = need <= 140 || latest.count > 320 ? 128 : need <= 200 || latest.count > 160 ? 192 : 256;
        incoming.across = 4096 / incoming.cell;
        job.store(1);
        if (!plat_thread_spawn(read, nullptr, "armor screen", 0)) read(nullptr);
    }
    if (stocked) {
        memcpy(stock.pouch.worn, latest.worn, sizeof stock.pouch.worn);
        memcpy(stock.pouch.worn_entry, latest.worn_entry, sizeof stock.pouch.worn_entry);
        if (width && height) game_art::warm(fminf(width / 1280.f, height / 720.f), all_letters());
    }
    return stocked;
}

// stars: when the three are of one series but not upgraded enough, "" comes back and the stars each piece needs.
static std::string bonus_or_stars(const char actor[ARMOR_PARTS][ARMOR_ACTOR], int *stars) {
    // the set bonus row lowers the stars a piece needs (armor_sets.c host_set_bonus): one star (rank 2) or none
    const char *rule = cfg_value("TOTK_FULL_SET_BONUS");
    const int need = !strcmp(rule, "any") ? 1 : !strcmp(rule, "star1") ? 2 : 99;
    ArmorPiece pc[ARMOR_PARTS];
    bool asleep = false;
    for (int p = 0; p < ARMOR_PARTS; p++) {
        if (!actor[p][0]) return "";
        armor_piece(actor[p], &pc[p]);
        if (!pc[p].series[0] || strcmp(pc[p].series, pc[0].series)) return "";
        if (pc[p].bonus || pc[p].rank >= need) continue;
        if (pc[p].rank >= 3) return "";   // upgraded enough, and still none in the game's data
        asleep = true;
    }
    char words[ARMOR_FX][48], buf[64];
    const int n = armor_series_bonus(pc[0].series, words);
    if (asleep) {
        *stars = n ? std::min(need - 1, 2) : 0;
        return "";
    }
    std::string out;
    for (int i = 0; i < n; i++)
        out += (i ? std::string(", ") : std::string(menu_text(UI_MENU_ARMOR_BONUS)) + ": ") + armor_fx_text(words[i], buf, sizeof buf);
    return out;
}

std::string bonus(const char actor[ARMOR_PARTS][ARMOR_ACTOR]) {
    int stars;
    return bonus_or_stars(actor, &stars);
}

static std::string favorites_file(void) {
    return *armor_profile() ? std::string(armor_profile()) + "/armor-favorites.txt" : "";
}

std::vector<std::string> &favorites(void) {
    static std::vector<std::string> keys;
    static bool read_once;
    const std::string path = favorites_file();
    if (!read_once && !path.empty()) {
        read_once = true;
        if (FILE *f = fopen(path.c_str(), "r")) {
            char line[128];
            while (fgets(line, sizeof line, f)) {
                line[strcspn(line, "\r\n")] = 0;
                if (*line) keys.emplace_back(line);
            }
            fclose(f);
        }
    }
    return keys;
}

bool favorites_save(void) {
    FILE *f = fopen(favorites_file().c_str(), "w");
    if (!f) return false;
    for (auto &key : favorites()) fprintf(f, "%s\n", key.c_str());
    const bool failed = ferror(f);
    return fclose(f) == 0 && !failed;
}

// ---- effects

Sign sign_of(const char *word) {
    static const struct { const char *word; Sign sign; } signs[] = {
        {"ResistCold", game_art::SIGN_COLD}, {"ResistHot", game_art::SIGN_HEAT}, {"ResistBurn", game_art::SIGN_FLAME},
        {"NoBurning", game_art::SIGN_FLAME}, {"ResistElectric", game_art::SIGN_SHOCK}, {"ResitLightning", game_art::SIGN_LIGHTNING},
        {"QuietnessUp", game_art::SIGN_STEALTH}, {"AttackUp", game_art::SIGN_ATTACK}, {"AttackUpBone", game_art::SIGN_ATTACK},
        {"AttackUpHot", game_art::SIGN_ATTACK_HOT}, {"ChargePowerUpHot", game_art::SIGN_ATTACK_HOT},
        {"AttackUpCold", game_art::SIGN_ATTACK_COLD}, {"ChargePowerUpCold", game_art::SIGN_ATTACK_COLD},
        {"AttackUpThunderstorm", game_art::SIGN_ATTACK_STORM}, {"ChargePowerUpThunderstorm", game_art::SIGN_ATTACK_STORM},
        {"DecreaseChargeAttackStamina", game_art::SIGN_CHARGE}, {"ClimbSpeedUp", game_art::SIGN_CLIMB},
        {"ClimbSpeedUpOnlyHorizontaly", game_art::SIGN_CLIMB}, {"DecreaseWallJumpStamina", game_art::SIGN_CLIMB},
        {"SwimSpeedUp", game_art::SIGN_SWIM}, {"DecreaseSwimStamina", game_art::SIGN_SWIM},
        {"MiasmaGuard", game_art::SIGN_GLOOM_GUARD}, {"MiasmaDefenseUp", game_art::SIGN_GLOOM_GUARD},
        {"NightGlow", game_art::SIGN_GLOW}, {"LightEmission", game_art::SIGN_GLOW}, {"LightFootprint", game_art::SIGN_GLOW},
        {"NightMoveSpeedUp", game_art::SIGN_SPEED}, {"SandMoveUp", game_art::SIGN_SAND}, {"NotSlippy", game_art::SIGN_SLIP},
        {"NoSlip", game_art::SIGN_SLIP}, {"Moisturizing", game_art::SIGN_SLIP}, {"DivingMobilityUp", game_art::SIGN_DIVE},
        {"RupeeGuard", game_art::SIGN_RUPEE}, {"DecreaseZonauEnergy", game_art::SIGN_BATTERY},
        {"ZonauEnergyHealUp", game_art::SIGN_BATTERY}};
    for (auto &s : signs)
        if (!strcmp(s.word, word)) return s.sign;
    return game_art::SIGN_NONE;
}

using armor_rows::Effect;
static void add_effects(std::vector<Effect> &all, const ArmorPiece &pc) {
    std::vector<Effect> own;
    for (int j = 0; j < pc.nfx; j++) {
        char buf[64];
        own.push_back({armor_fx_text(pc.fx[j], buf, sizeof buf), sign_of(pc.fx[j])});
    }
    armor_rows::add_effects(all, own);
}

// ---- what the player is doing

struct Row {
    std::vector<int> list;   // places in the pouch, the circle
    int at;                  // the piece on Link, -1 when the search leaves it out
    float focus;             // 0 a row beside, 1 the row in hand
    int from;                // the last flip's direction
    uint64_t flipped;
};
static struct {
    uint64_t seen, appeared;
    uint64_t wear_ns;        // when A last put something on
    unsigned opened;         // which opening of the tab this is
    int row;
    bool outfits, find;
    Names pick, before;      // before: what was tried on when the outfits came up
    std::vector<Outfit> all;
    std::vector<int> circle; // the outfits the search leaves
    int outfit;              // the one shown, in the circle
    unsigned built;          // the stock's generation the outfits were made of
    std::vector<Effect> effects;   // of the whole pouch
    int effect;              // the one looked for, -1 any
    Row rows[ARMOR_PARTS];
    int naming;              // the outfit saved under this number, plus one, gets its name; 0 none
    bool fresh_set;          // it was not saved before: Cancel saves nothing
    int key;                 // the key in hand on the letters
    Names keep;              // its pieces
    std::string name;
} v = {.row = ARMOR_UPPER, .effect = -1};

static const Names &worn(void) { return *(const Names *)stock.pouch.worn; }
static int place(const char *actor) {
    for (int i = 0; *actor && i < stock.pouch.count; i++)
        if (!strcmp(stock.pouch.actor[i], actor)) return i;
    return -1;
}
static bool costume(const char *actor) { return armor_preview_is_costume(actor) != 0; }

static bool has_effect(const ArmorPiece &pc) {
    if (v.effect < 0) return true;
    for (int j = 0; j < pc.nfx; j++) {
        char buf[64];
        if (v.effects[v.effect].text == armor_fx_text(pc.fx[j], buf, sizeof buf)) return true;
    }
    return false;
}

static void make_effects(void) {
    const std::string was = v.effect >= 0 && v.effect < (int)v.effects.size() ? v.effects[v.effect].text : "";
    v.effects.clear();
    v.effect = -1;
    for (int i = 0; i < stock.pouch.count; i++)
        if (part_of(i) >= 0) add_effects(v.effects, stock.pieces[i]);
    std::sort(v.effects.begin(), v.effects.end(), [](const Effect &a, const Effect &b) { return a.text < b.text; });
    for (int i = 0; i < (int)v.effects.size(); i++)
        if (v.effects[i].text == was) v.effect = i;
}

// The piece a saved one became: an upgraded piece is an actor of its own with the same name in the same series. The
// one with the most stars, "" when the player has none.
static const char *heir(const char *actor, int part) {
    ArmorPiece was;
    int best = -1;
    if (!armor_piece(actor, &was)) return "";
    for (int i = 0; i < stock.pouch.count; i++) {
        const ArmorPiece &pc = stock.pieces[i];
        if (part_of(i) == part && !strcmp(pc.name, was.name) && !strcmp(pc.series, was.series) && (best < 0 || pc.rank > stock.pieces[best].rank)) best = i;
    }
    return best < 0 ? "" : stock.pouch.actor[best];
}

// The player's saved sets first, as they are numbered, then every series he has two or more parts of.
static void make_outfits(void) {
    v.outfit = -1;
    v.circle.clear();
    v.all.clear();
    {
        static ArmorState st;   // ARMOR_SETS sets: kept off the stack
        armor_sets_state(&st);
        for (int i = 0; i < ARMOR_SETS; i++) {
            Outfit o;
            bool any = false, grew = false;
            for (int p = 0; p < ARMOR_PARTS; p++) {   // the sets follow their pieces through the upgrades
                char (&actor)[ARMOR_ACTOR] = st.sets[i].set.actor[p];
                if (!actor[0] || place(actor) >= 0) continue;
                if (const char *now = heir(actor, p); *now) snprintf(actor, ARMOR_ACTOR, "%s", now), grew = true;
            }
            if (grew) armor_sets_put(i, st.sets[i].set.actor, st.sets[i].set.name);
            for (int p = 0; p < ARMOR_PARTS; p++)
                if (st.sets[i].used && place(st.sets[i].set.actor[p]) >= 0) {
                    memcpy(o.wear.actor[p], st.sets[i].set.actor[p], ARMOR_ACTOR);
                    any = true;
                }
            if (!any) continue;
            for (int p = 0; p < ARMOR_PARTS; p++) o.bare[p] = !st.sets[i].set.actor[p][0];
            char title[ARMOR_TEXT];
            armor_sets_title(&st, i, title, sizeof title);
            o.title = title, o.set = i;
            v.all.push_back(o);
        }
    }
    const auto &fav = favorites();
    for (int turn = 0; turn < 2; turn++)
        for (const auto &g : stock.groups) {
            if ((std::find(fav.begin(), fav.end(), g.key) == fav.end()) != (turn == 1)) continue;
            for (const auto &combo : wardrobe::variants(g, stock.pouch, stock.pieces.data(), true)) {
                Outfit o;
                for (int p = 0; p < ARMOR_PARTS; p++)
                    if (combo[p] >= 0) memcpy(o.wear.actor[p], stock.pouch.actor[combo[p]], ARMOR_ACTOR);
                o.title = g.title;
                o.series = stock.pieces[g.items.front()].series;
                v.all.push_back(o);
            }
        }
    for (Outfit &o : v.all) {
        o.search = wardrobe::fold(o.title) + " " + wardrobe::fold(bonus(o.wear.actor));
        for (int p = 0; p < ARMOR_PARTS; p++)
            if (int i = place(o.wear.actor[p]); i >= 0) o.search += " " + stock.search[i];
    }
    v.built = generation;
}

// The circles for the search as it is now.
static void make_lists(const char *query) {
    struct Hit { int i, score; };
    const Names on = armor_rows::shown(worn(), v.pick);
    std::vector<Hit> hits[ARMOR_PARTS];
    const auto &fav = favorites();
    for (int turn = 0; turn < 2; turn++)
        for (const auto &g : stock.groups) {
            if ((std::find(fav.begin(), fav.end(), g.key) == fav.end()) != (turn == 1)) continue;
            for (int i : g.items) {
                const int p = part_of(i), score = *query ? wardrobe::match(stock.search[i], query) : 0;
                if (p < 0 || score >= 10000 || !has_effect(stock.pieces[i])) continue;
                // more copies of one piece go on as the same one, so it is there once
                if (std::none_of(hits[p].begin(), hits[p].end(), [&](Hit h) { return !strcmp(stock.pouch.actor[h.i], stock.pouch.actor[i]); }))
                    hits[p].push_back({i, score});
            }
        }
    for (int p = 0; p < ARMOR_PARTS; p++) {
        if (*query) std::stable_sort(hits[p].begin(), hits[p].end(), [](Hit a, Hit b) { return a.score < b.score; });
        Row &r = v.rows[p];
        r.list.clear(), r.at = -1;
        for (Hit h : hits[p]) {
            if (!strcmp(stock.pouch.actor[h.i], on.actor[p])) r.at = (int)r.list.size();
            r.list.push_back(h.i);
        }
    }
    if (!v.outfits) return;
    const int kept = v.outfit >= 0 ? v.circle[v.outfit] : -1;
    std::vector<Hit> found;
    for (int i = 0; i < (int)v.all.size(); i++) {
        const int score = *query ? wardrobe::match(v.all[i].search, query) : 0;
        bool fits = v.effect < 0;
        for (int p = 0; p < ARMOR_PARTS && !fits; p++)
            if (int k = place(v.all[i].wear.actor[p]); k >= 0) fits = has_effect(stock.pieces[k]);
        if (score < 10000 && fits) found.push_back({i, score});
    }
    if (*query) std::stable_sort(found.begin(), found.end(), [](Hit a, Hit b) { return a.score < b.score; });
    v.circle.clear();
    for (Hit h : found) v.circle.push_back(h.i);
    // The preview can include worn pieces hidden by a search. A costume covers all three slots.
    const char *series[ARMOR_PARTS] = {};
    if (std::none_of(on.actor, on.actor + ARMOR_PARTS, costume))
        for (int p = 0; p < ARMOR_PARTS; p++)
            if (int i = place(on.actor[p]); i >= 0) series[p] = stock.pieces[i].series;
    v.outfit = armor_rows::outfit_position(v.all, v.circle, kept, worn(), v.pick, series);
}

static void go(int row, int by, uint64_t now) {
    if (v.outfits) {
        const int at = armor_rows::flip((int)v.circle.size(), v.outfit, by);
        if (at < 0) return;
        v.outfit = at;
        v.pick = armor_rows::picks_of(v.all[v.circle[at]], worn());
        for (Row &r : v.rows) r.from = by > 0 ? 1 : -1, r.flipped = now;
        return;
    }
    Row &r = v.rows[row];
    const int at = armor_rows::flip((int)r.list.size(), r.at, by);
    v.row = row;
    if (at < 0 || at == r.at) return;
    armor_rows::choose(v.pick, worn(), row, stock.pouch.actor[r.list[at]], costume);
    r.at = at, r.from = by > 0 ? 1 : -1, r.flipped = now;
}

// What Link shows now as an outfit to save: a costume is all three parts at once.
static Names outfit_now(void) {
    Names on = armor_rows::shown(worn(), v.pick);
    for (int p = 0; p < ARMOR_PARTS; p++)
        if (costume(on.actor[p]))
            for (int q = 0; q < ARMOR_PARTS; q++)
                if (q != p) on.actor[q][0] = 0;
    return on;
}

// The saved outfit Link shows now, with nothing on where it has an empty part; -1 none. Of several the one with the most
// pieces: one that misses a piece can match beside a whole one.
static int saved_now(void) {
    const Names on = outfit_now();
    int best = -1, most = 0;
    for (int i = 0; i < (int)v.all.size(); i++) {
        if (v.all[i].set < 0) continue;
        int parts = 0;
        for (int p = 0; p < ARMOR_PARTS && parts >= 0; p++)
            if (v.all[i].wear.actor[p][0]) parts = strcmp(v.all[i].wear.actor[p], on.actor[p]) ? -9 : parts + 1;
            else if (v.all[i].bare[p] && on.actor[p][0]) parts = -9;
        if (parts > most) best = i, most = parts;
    }
    return best;
}

static void begin_name(void) {
    int i = v.outfits && v.outfit >= 0 && v.all[v.circle[v.outfit]].set >= 0 ? v.circle[v.outfit] : saved_now();
    v.fresh_set = i < 0;
    if (i >= 0) {
        v.naming = v.all[i].set + 1;
        static ArmorState st;
        armor_sets_state(&st);
        v.name = st.sets[v.naming - 1].set.name;
    } else {
        v.keep = outfit_now();
        if (!v.keep.actor[0][0] && !v.keep.actor[1][0] && !v.keep.actor[2][0]) return;
        const int free = armor_sets_free();
        if (free < 0) return menu_toast(UI_MENU_ARMOR_FULL, 3500);
        v.naming = free + 1, v.name = "";
    }
    v.key = 11;
}

// The letters: four rows of ten, then the words under them.
static const char letters[] = "1234567890qwertyuiopasdfghjkl-zxcvbnm'&.";
enum { KEY_WORD_SPACE = 40, KEY_WORD_ERASE, KEY_WORD_DONE, KEY_WORD_DELETE, HIT_KEY = 2000 };
static void end_name(bool keep) {
    if (keep) {
        const size_t from = v.name.find_first_not_of(' '), to = v.name.find_last_not_of(' ');
        std::string name = from == std::string::npos ? "" : v.name.substr(from, to - from + 1);
        if (!name.empty()) name = armor_rows::unique(v.all, name, v.naming - 1);
        if (v.fresh_set) armor_sets_put(v.naming - 1, v.keep.actor, name.c_str());
        else armor_sets_name(v.naming - 1, name.c_str());   // its pieces stay, one that is gone too
    }
    v.naming = 0;
    make_outfits();
}
static void type(int c) {
    if (c == '\r') return end_name(true);
    if (c == '\b') {
        if (!v.name.empty()) {   // a whole UTF-8 letter
            while (v.name.size() > 1 && (v.name.back() & 0xC0) == 0x80) v.name.pop_back();
            v.name.pop_back();
        }
        return;
    }
    if (v.name.size() >= 32) return;
    if (c >= 'a' && c <= 'z' && (v.name.empty() || v.name.back() == ' ')) c += 'A' - 'a';
    v.name += (char)c;
}
static void press_key(int k) {
    v.key = k;
    if (k < KEY_WORD_SPACE) type(letters[k]);
    else if (k == KEY_WORD_SPACE) type(' ');
    else if (k == KEY_WORD_ERASE) type('\b');
    else if (k == KEY_WORD_DONE) end_name(true);
    else if (!v.fresh_set) {
        armor_sets_clear(v.naming - 1);
        end_name(false);
    }
}
static void act_name(int what) {
    const int last = v.fresh_set ? 3 : 4, row = v.key / 10, col = v.key % 10;
    if (what >= HIT_KEY) return press_key(what - HIT_KEY);
    if (what >= ARMOR_ACT_CHAR) return type(what - ARMOR_ACT_CHAR);
    switch (what) {
    case ARMOR_ACT_LEFT:
    case ARMOR_ACT_RIGHT: {
        const int n = row < 4 ? 10 : last;
        v.key = row * 10 + (col + n + (what == ARMOR_ACT_LEFT ? -1 : 1)) % n;
        break;
    }
    case ARMOR_ACT_UP:
    case ARMOR_ACT_DOWN: {
        const int to = (row + 5 + (what == ARMOR_ACT_UP ? -1 : 1)) % 5;
        v.key = to * 10 + (to == 4 && row < 4 ? col * last / 10 : row == 4 && to < 4 ? (col * 20 + 10) / (last * 2) : col);
        break;
    }
    case ARMOR_ACT_WEAR: press_key(v.key); break;
    case ARMOR_ACT_OUTFITS: type('\b'); break;
    case ARMOR_ACT_FIND: end_name(true); break;
    case ARMOR_ACT_BACK: end_name(false); break;
    default: break;
    }
}

static bool can_remove_row(void) {
    if (v.outfits || v.find || v.naming || v.row < 0 || v.row >= ARMOR_PARTS) return false;
    if (!armor_rows::settled(v.wear_ns, plat_now_ns())) return false;
    const Row &r = v.rows[v.row];
    return r.at >= 0 && r.at < (int)r.list.size() &&
           armor_rows::can_remove(worn(), v.pick, v.row, stock.pouch.actor[r.list[r.at]], v.outfits);
}

static void act(int what, uint64_t now) {
    if (v.naming) return act_name(what);
    if (v.find) {
        const int n = (int)v.effects.size() + 1;
        if (what == ARMOR_ACT_LEFT || what == ARMOR_ACT_RIGHT) v.effect = (v.effect + 1 + n + (what == ARMOR_ACT_LEFT ? -1 : 1)) % n - 1;
        else if (what == ARMOR_ACT_WEAR || what == ARMOR_ACT_FIND || what == ARMOR_ACT_OUTFITS) v.find = false;
        else if (what == ARMOR_ACT_BACK) v.find = false, v.effect = -1, inv_armor_query_clear();
        return;
    }
    switch (what) {
    case ARMOR_ACT_UP:
    case ARMOR_ACT_DOWN:
        if (!v.outfits) v.row = (v.row + ARMOR_PARTS + (what == ARMOR_ACT_UP ? -1 : 1)) % ARMOR_PARTS;
        break;
    case ARMOR_ACT_LEFT: go(v.row, -1, now); break;
    case ARMOR_ACT_RIGHT: go(v.row, 1, now); break;
    case ARMOR_ACT_WEAR:
        if (!armor_rows::same(v.pick, Names{})) armor_pouch_wear(v.pick.actor), v.wear_ns = plat_now_ns();
        else if (can_remove_row()) armor_pouch_remove(v.row, worn().actor[v.row]);
        break;
    case ARMOR_ACT_OUTFITS:
        v.outfits = !v.outfits;
        if (v.outfits) make_outfits(), v.before = v.pick;
        break;
    case ARMOR_ACT_FIND: v.find = true; break;
    case ARMOR_ACT_SAVE: begin_name(); break;
    case ARMOR_ACT_BACK:
        if (v.outfits) v.outfits = false, v.pick = v.before;
        break;
    default: break;
    }
}

// ---- the drawing, on a page of 1280 x 720

static VkDescriptorSet pictures;
static void picture(int i, float x, float y, float size, float a) {
    if (!pictures || i < 0 || !stock.has_icon[i]) return;
    const int rows = (stock.pouch.count + stock.across - 1) / stock.across;
    const float edge = .5f / stock.cell, u = (float)(i % stock.across), w = (float)(i / stock.across);
    dl->AddImage((ImTextureID)pictures, at(x - size / 2, y - size / 2), at(x + size / 2, y + size / 2),
                 ImVec2((u + edge) / stock.across, (w + edge) / rows), ImVec2((u + 1 - edge) / stock.across, (w + 1 - edge) / rows),
                 IM_COL32(255, 255, 255, (int)(255 * std::clamp(a * A, 0.f, 1.f))));
}

static Sign drawn_sign(const Effect &e) { return game_art::has((Sign)e.sign) ? (Sign)e.sign : game_art::SIGN_NONE; }

// The signs of a piece at the lower right of its picture: one large, more of them smaller in columns going up.
static void piece_signs(int piece, float x, float y, float size, float a) {
    std::vector<Effect> fx;
    add_effects(fx, stock.pieces[piece]);
    std::vector<Sign> signs;   // climbing and jumping while climbing share one
    for (const Effect &e : fx)
        if (const Sign s = drawn_sign(e); s != game_art::SIGN_NONE && std::find(signs.begin(), signs.end(), s) == signs.end()) signs.push_back(s);
    const int n = (int)signs.size(), high = 4;
    const float big = n > 1 ? 32 : 40, step = size * .22f;
    for (int i = 0; i < n; i++) sign(signs[i], x + size * (n > 1 ? .36f : .3f) - i / high * step, y + size * (n > 1 ? .34f : .28f) - i % high * step, big, INK, a);
}

// A line of effects from x on, each with its sign and words, and with its level when more than one piece gives it. Long
// lines keep every effect: the last ones show their sign alone, and then the whole line gets smaller.
static void effect_line(const std::vector<Effect> &fx, float x, float y, float room) {
    std::vector<float> words, signs;
    std::vector<bool> named;
    for (const Effect &e : fx) {
        const bool has = drawn_sign(e) != game_art::SIGN_NONE;
        const float level = e.level > 1 ? 16 : 0;
        words.push_back((has ? 32 : 0) + wide(e.text.c_str(), 20) + level + 22);
        signs.push_back(has ? 32 + level + 8 : 0);
    }
    const float need = armor_rows::fit(words, signs, room, named), k = need > room ? room / need : 1;
    for (size_t i = 0; i < fx.size(); i++) {
        float in = x;
        if (signs[i] > 0) sign((Sign)fx[i].sign, in + 12 * k, y - 7 * k, 40 * k, INK), in += 32 * k;
        if (named[i]) in += say(in, y, 20 * k, DIM, fx[i].text.c_str());
        if (fx[i].level > 1) say(in + (named[i] ? 6 : 0) * k, y, 20 * k, GOLD, fx[i].level > 2 ? "3" : "2", true);
        x += (named[i] ? words[i] : signs[i]) * k;
    }
}
static const float row_y[ARMOR_PARTS] = {158, 322, 500};

// How far a flip has come: the row slides in from the side it was flipped to.
static float slide(const Row &r, uint64_t now, float *alpha) {
    const bool still = cfg_int("TOTK_INV_CAM_TRANSITION_MS") == 0;   // the player wants no camera glide either
    const float k = still || !r.flipped ? 1 : fminf(1, (now - r.flipped) / 130e6f), ease = 1 - powf(1 - k, 3);
    *alpha = mix(.55f, 1, ease);
    return r.from * 56 * (1 - ease);
}

// Thin lines between head, body and legs that fade out toward Link and the edge.
static void draw_lines(void) {
    static const float y[2] = {240, 412}, edge = 56, in = 150, out = 380, end = 476;
    const ImU32 full = color(INK, .24f), none = color(INK, 0);
    for (int i = 0; i < 2; i++) {
        for (int side = 0; side < 2; side++) {
            auto part = [&](float x0, float x1, ImU32 c0, ImU32 c1) {
                if (side) x0 = 1280 - x0, x1 = 1280 - x1, std::swap(x0, x1), std::swap(c0, c1);
                const ImVec2 p = at(x0, y[i]), q = at(x1, y[i]);
                dl->AddRectFilledMultiColor(p, ImVec2(q.x, p.y + fmaxf(1, 1.5f * S)), c0, c1, c1, c0);
            };
            part(edge, in, none, full), part(in, out, full, full), part(out, end, full, none);
        }
    }
}

static void draw_row(int p, uint64_t now) {
    const Row &r = v.rows[p];
    const int n = (int)r.list.size();
    float glow;
    const float off = slide(r, now, &glow), f = r.focus;
    static constexpr int most = 3;
    static const float in[most] = {162, 144, 128}, pos[most] = {246, 414, 566}, beside = 118, first = 206, step = 130;
    const float y = row_y[p] - (p == ARMOR_LOWER ? 12 * f : 0);   // large legs stay clear of the name
    for (int k = -most; k <= most; k++) {
        const int i = armor_rows::beside(n, r.at, k, most);
        if (i < 0) continue;
        const int d = abs(k) - 1, side = k > 0 ? 1 : -1, piece = r.list[i];
        const float x = 640 + side * mix(first + step * d, pos[d], f) + off, size = mix(beside, in[d], f);
        const float a = mix(.82f * (1 - .12f * d), d == most - 1 ? 0 : 1 - .14f * d, f) * glow;
        if (a <= .01f) continue;
        picture(piece, x, y, size, a);
        if (!strcmp(stock.pouch.actor[piece], worn().actor[p])) check(x - size * .34f, y + size * .3f, 15);
        if (f > .5f) piece_signs(piece, x, y, size, .95f * (f * 2 - 1) * a);
        hits.push_back({at(x - size / 2, y - size / 2), at(x + size / 2, y + size / 2), p, k, 0});
    }
    for (int side = -1; side <= 1 && n > 1; side += 2) {
        const float x = 640 + side * 132;
        arrow(x, y, side, f);
        hits.push_back({at(x - 34, y - 60), at(x + 34, y + 60), p, side, 0});
    }
}

// Whole outfits: each stands beside Link as a column, its pieces at the heights they are worn.
static void draw_outfits(uint64_t now) {
    const int n = (int)v.circle.size();
    float glow;
    const float off = slide(v.rows[0], now, &glow);
    for (int k = -3; k <= 3; k++) {
        const int i = armor_rows::beside(n, v.outfit, k, 3);
        if (i < 0) continue;
        const int d = abs(k) - 1, side = k > 0 ? 1 : -1;
        const float x = 640 + side * (222 + 136 * d) + off, size = 128 - 10 * d, a = (1 - .16f * d) * glow;
        for (int p = 0; p < ARMOR_PARTS; p++) picture(place(v.all[v.circle[i]].wear.actor[p]), x, row_y[p], size, a);
        hits.push_back({at(x - 64, 96), at(x + 64, 560), 0, k, 0});
    }
    for (int side = -1; side <= 1 && n > 1; side += 2) {
        const float x = 640 + side * 132, y = row_y[ARMOR_UPPER];
        arrow(x, y, side, 1);
        hits.push_back({at(x - 34, y - 60), at(x + 34, y + 60), 0, side, 0});
    }
}

static void draw_tabs(const char *query) {
    say(48, 62, 34, INK, menu_text(UI_MENU_POUCH_ARMOR), true, 0, 270);
    std::string filter = *query ? query : "";
    if (v.effect >= 0) filter += (filter.empty() ? "" : ", ") + v.effects[v.effect].text;
    if (!filter.empty() && !v.find) say(48, 90, 18, GOLD, (std::string(menu_text(UI_MENU_POUCH_FIND)) + ": " + filter).c_str(), false, 0, 300);
    tabs(0, !v.naming);
}

// Below Link: what to look for, one effect after the other.
static void draw_find(const char *query, bool typing) {
    const int n = (int)v.effects.size() + 1, at_now = v.effect + 1, most = 9;
    const int first = std::clamp(at_now - most / 2, 0, std::max(0, n - most)), end = std::min(n, first + most);
    float x = 640 - (end - first - 1) * 31.f;
    for (int i = first; i < end; i++, x += 62) {
        const bool here = i == at_now;
        if (here) dl->AddRectFilled(at(x - 12, 676), at(x + 12, 678.5f), color(INK, .92f), 1.5f * S);
        const Sign s = i ? (Sign)v.effects[i - 1].sign : game_art::SIGN_ARMOR;
        if (i && !game_art::has(s)) dl->AddCircleFilled(at(x, 651), 6 * S, color(INK, here ? 1 : .55f));   // the game has no sign for it
        else sign(s, x, 651, here ? 44 : 38, INK, here ? 1 : .55f);
    }
    say(640, 706, 20, INK, v.effect < 0 ? menu_text(UI_MENU_POUCH_ANY) : v.effects[v.effect].text.c_str(), false, .5f, 700);
    std::string words = typing || *query ? std::string(menu_text(UI_MENU_POUCH_FIND)) + ": " + query + (typing ? "_" : "") : menu_text(UI_MENU_POUCH_TYPE);
    say(48, 598, *query || typing ? 34 : 20, *query || typing ? INK : DIM, words.c_str(), *query || typing, 0, 300);
}

// Two lines under the piece's name when it comes apart: the parts another piece hides, and what stays of it.
static std::string parts(const UiTextId (&list)[4]) {
    std::string out;
    for (int i = 0; i < 4 && list[i]; i++) out += (i ? ", " : "") + std::string(menu_text(list[i]));
    return out;
}
static int hiders(int split, int part) {   // how many different pieces the player has for the part that hide it
    static int last = -1, of_part, count;
    static unsigned of;
    if (last == split && of_part == part && of == generation) return count;
    last = split, of_part = part, of = generation;
    std::set<std::string> names;
    for (int i = 0; i < stock.pouch.count; i++)
        if (part_of(i) == part && stock.pieces[i].hides[split / 64] >> split % 64 & 1) names.insert(stock.pouch.actor[i]);
    return count = (int)names.size();
}
static void draw_split(const ArmorPiece (&pc)[ARMOR_PARTS], const Names &on) {
    const armor_rows::Split s = armor_rows::split_of(pc, on, v.outfits ? (int)ARMOR_PARTS : v.row, costume);
    if (s.split < 0) return;
    const ArmorSplit &what = *armor_split(s.split);
    const bool top = s.on == ARMOR_UPPER;   // a top's parts go for the legs, a headpiece's for the top
    char head[ARMOR_TEXT + 64];
    if (s.on != v.row || v.outfits) snprintf(head, sizeof head, menu_text(UI_MENU_SPLIT_ON), wardrobe::shown_name(pc[s.on].name).c_str());
    else if (s.hidden) snprintf(head, sizeof head, "%s", menu_text(top ? UI_MENU_SPLIT_WITH_LEGS : UI_MENU_SPLIT_WITH_TOP));
    else snprintf(head, sizeof head, menu_text(top ? UI_MENU_SPLIT_SOME_LEGS : UI_MENU_SPLIT_SOME_TOPS), hiders(s.split, top ? ARMOR_LOWER : ARMOR_UPPER));
    say(48, 654, 17, s.hidden ? LESS : DIM, (std::string(head) + ": " + parts(what.gone)).c_str(), false, 0, 520);
    if (what.stays[0]) say(48, 674, 17, s.hidden ? GREEN : DIM, (std::string(menu_text(UI_MENU_SPLIT_STAY)) + ": " + parts(what.stays)).c_str(), false, 0, 520);
}

// The three pieces the player has on, however far the rows are flipped, from the left end x on.
static void worn_row(float x, float y, float size, float step) {
    for (int p = 0; p < ARMOR_PARTS; p++, x += step) {
        const int i = place(worn().actor[p]);
        if (i >= 0) picture(i, x + step / 2, y, size, 1);
        else dl->AddRectFilled(at(x + step / 2 - 7, y - 1), at(x + step / 2 + 7, y + 1), color(INK, .3f));
    }
}
// The three pieces the player currently wears, in the upper right corner.
static void draw_worn(void) {
    worn_row(1238 - 3 * 58, 54, 62, 58);
}

// A number and, colored, how far it is from what the player wears now; from x to the right, returns the end.
static float with_change(float x, float y, float size, int number, int change) {
    char text[16];
    snprintf(text, sizeof text, "%d", number);
    sign(game_art::SIGN_DEFENSE, x + size * .55f, y - size * .35f, size * 1.6f, INK);
    x += size * 1.35f;
    x += say(x, y, size, INK, text, true);
    if (!change) return x;
    snprintf(text, sizeof text, "%+d", change);
    return x + 8 + say(x + 8, y, size * .8f, change > 0 ? GREEN : LESS, text, true);
}
static float change_width(float size, int number, int change) {
    char text[16];
    snprintf(text, sizeof text, "%d", number);
    float w = size * 1.35f + wide(text, size, true);
    if (change) snprintf(text, sizeof text, "%+d", change), w += 8 + wide(text, size * .8f, true);
    return w;
}
// Signs with their level, from x to the right.
static float signs(const std::vector<Effect> &fx, float x, float y, float size, float step, bool draw) {
    for (const Effect &e : fx) {
        if (drawn_sign(e) == game_art::SIGN_NONE) continue;
        if (draw) {
            sign((Sign)e.sign, x + step / 2, y, size, INK);
            if (e.level > 1) say(x + step / 2 + size * .25f, y + size * .4f, size * .5f, GOLD, e.level > 2 ? "3" : "2", true);
        }
        x += step;
    }
    return x;
}
// The effects of one list that the other lacks or has at a lower level, as words.
static std::string only_in(const std::vector<Effect> &a, const std::vector<Effect> &b) {
    std::string out;
    for (const Effect &e : a) {
        const auto had = std::find_if(b.begin(), b.end(), [&](const Effect &o) { return o.text == e.text; });
        if (had != b.end() && had->level >= e.level) continue;
        out += (out.empty() ? "" : ", ") + e.text + (e.level > 1 ? " " + std::to_string(e.level) : "");
    }
    return out;
}
// Piece defense and effects on the left; total defense, outfit effects, what it gains and loses against what is worn,
// saved outfit name and set bonus on the right.
static void draw_short(const std::vector<Effect> &fx, const std::vector<Effect> &all, int defense, int change, int total, int more,
                       const ArmorPiece (&shown)[ARMOR_PARTS], const Names &on) {
    float x = 48;
    if (defense >= 0) x = with_change(x, 634, 22, defense, change) + 20;
    effect_line(fx, x, 634, 552 - x);
    const armor_rows::Split s = armor_rows::split_of(shown, on, v.outfits ? (int)ARMOR_PARTS : v.row, costume);
    int stars = 0;
    std::string extra = bonus_or_stars(on.actor, &stars);
    const bool asleep = extra.empty() && stars;
    if (asleep) {
        char line[160];
        snprintf(line, sizeof line, menu_text(UI_MENU_POUCH_STARS), stars);
        extra = line;
    }
    const unsigned extra_rgb = asleep ? DIM : GOLD;
    const int saved = v.outfits ? -1 : saved_now();   // the outfits already have their name on the left
    const std::string set_name = saved < 0 ? "" : v.all[saved].title;
    const float w = change_width(34, total, more);
    with_change(1232 - w, 598, 34, total, more);
    // every effect of the outfit stays beside its defense; the left side of whole outfits lists them already
    float left = 1232 - w - 18;
    if (!v.outfits) {
        if (const float have = signs(all, 0, 0, 0, 40, false); have > 0) signs(all, left - have, 587, 40, 40, true), left -= have + 10;
        std::string words;   // the effects the game has no sign for
        for (const Effect &e : all)
            if (drawn_sign(e) == game_art::SIGN_NONE) words += (words.empty() ? "" : ", ") + e.text + (e.level > 1 ? " " + std::to_string(e.level) : "");
        if (!words.empty()) {
            const float room = fminf(wide(words.c_str(), 18, false), fmaxf(left - 740, 60));
            say(left, 594, 18, DIM, words.c_str(), false, 1, room);   // clear of Link's feet
        }
    }
    std::vector<Effect> before;
    for (int p = 0; p < ARMOR_PARTS; p++)
        if (const int i = place(worn().actor[p]); i >= 0) add_effects(before, stock.pieces[i]);
    const std::string more_fx = only_in(all, before), less_fx = only_in(before, all);
    float y = 632;
    if (!more_fx.empty()) say(1232, y, 18, GREEN, ("+ " + more_fx).c_str(), false, 1, 560), y += 24;
    if (!less_fx.empty()) say(1232, y, 18, LESS, ("- " + less_fx).c_str(), false, 1, 560), y += 24;
    float end = 1232;   // the last line: the saved outfit's name, then the set bonus
    if (!extra.empty()) say(end, y, 18, extra_rgb, extra.c_str(), false, 1, 300), end -= fminf(wide(extra.c_str(), 18, false), 300) + 18;
    if (saved >= 0) say(end, y, 18, INK, set_name.c_str(), true, 1, 180);
    if (s.hidden) draw_split(shown, on);
}

static void draw_words(void) {
    const Names on = armor_rows::shown(worn(), v.pick);
    int total = 0, now = 0;
    bool known = true;
    ArmorPiece shown[ARMOR_PARTS] = {};
    for (int p = 0; p < ARMOR_PARTS; p++) {
        ArmorPiece pc;
        if (on.actor[p][0]) armor_piece(on.actor[p], &pc), shown[p] = pc, total += std::max(pc.defense, 0), known = known && pc.defense >= 0;
        if (worn().actor[p][0]) armor_piece(worn().actor[p], &pc), now += std::max(pc.defense, 0);
    }
    std::vector<Effect> worn_fx, fx;   // of the three pieces together, and what the left side lists of them
    for (int p = 0; p < ARMOR_PARTS; p++)
        if (int i = place(on.actor[p]); i >= 0) add_effects(worn_fx, stock.pieces[i]);
    // left: the piece in hand, or the outfit
    std::string name;
    int defense = -1, stars = 0;
    bool wears = true;
    if (v.outfits) {
        name = v.outfit >= 0 ? v.all[v.circle[v.outfit]].title : menu_text(v.circle.empty() ? UI_MENU_SLOT_NONE : UI_MENU_POUCH_OWN);
        for (int p = 0; p < ARMOR_PARTS; p++) wears = wears && !v.pick.actor[p][0];
        fx = worn_fx;
    } else {
        const int i = place(on.actor[v.row]);
        wears = i >= 0 && !v.pick.actor[v.row][0];
        if (i >= 0) name = wardrobe::shown_name(stock.pieces[i].name), defense = stock.pieces[i].defense, stars = std::min(stock.pieces[i].rank - 1, 4), add_effects(fx, stock.pieces[i]);
        else name = menu_text(UI_MENU_POUCH_NOTHING);
        if (v.rows[v.row].list.empty()) name = menu_text(UI_MENU_SLOT_NONE), defense = -1, stars = 0, fx.clear(), wears = false;
        for (Effect &e : fx)   // the level the piece reaches with the other two
            for (const Effect &all : worn_fx)
                if (all.text == e.text) e.level = all.level;
    }
    float x = 48 + fminf(say(48, 598, 34, INK, name.c_str(), true, 0, 420), 420) + 20;
    for (int i = 0; i < stars; i++, x += 17) star(x, 586, 8);
    if (wears) check(x + 6, 587, 18), x += 26;
    if (v.outfits && v.outfit >= 0 && v.all[v.circle[v.outfit]].set >= 0)
        x += 6 + say(x + 6, 597, 18, GOLD, menu_text(UI_MENU_POUCH_SAVED), false, 0, 160);
    ArmorPiece pc;
    int change = 0;
    if (!v.outfits && worn().actor[v.row][0] && defense >= 0) armor_piece(worn().actor[v.row], &pc), change = pc.defense >= 0 ? defense - pc.defense : 0;
    draw_short(fx, worn_fx, defense, change, total, known ? total - now : 0, shown, on);
}

static const float KEYS = 700;   // their line, under the two lines about a piece that comes apart
static void draw_keys(void) {
    struct Key { const char *name; UiTextId does; int act; };
    static const Key rows_l[] = {{"A", UI_MENU_POUCH_WEAR, ARMOR_ACT_WEAR}, {"X", UI_MENU_POUCH_OUTFITS, ARMOR_ACT_OUTFITS}, {"X", UI_MENU_POUCH_SAVE, ARMOR_ACT_SAVE}, {"Y", UI_MENU_POUCH_FIND, ARMOR_ACT_FIND}};
    static const Key sets_l[] = {{"A", UI_MENU_POUCH_WEAR, ARMOR_ACT_WEAR}, {"X", UI_MENU_POUCH_PIECES, ARMOR_ACT_OUTFITS}, {"X", UI_MENU_POUCH_SAVE, ARMOR_ACT_SAVE}, {"Y", UI_MENU_POUCH_FIND, ARMOR_ACT_FIND}, {"B", UI_MENU_POUCH_BACK, ARMOR_ACT_BACK}};
    static const Key find_l[] = {{"A", UI_MENU_POUCH_DONE, ARMOR_ACT_WEAR}, {"B", UI_MENU_POUCH_CLEAR, ARMOR_ACT_BACK}};
    // a pose is one key in two parts: its first part has no words
    static const Key right[] = {{"RS", UI_MENU_POUCH_TURN, 0}, {"ZL", UI_MENU_POUCH_POSE, 0}, {"ZR", UI_MENU_POUCH_POSE, 0}, {"L3", UI_MENU_POUCH_LOOK, 0}, {"R3", UI_MENU_POUCH_GAME, 0}};
    const Key *left = v.find ? find_l : v.outfits ? sets_l : rows_l;
    const int n = v.find ? 2 : v.outfits ? 5 : 4;
    const bool named = v.outfits ? v.outfit >= 0 && v.all[v.circle[v.outfit]].set >= 0 : saved_now() >= 0;
    float x = 48;
    for (int i = 0; i < n; i++) {
        const bool remove = left[i].act == ARMOR_ACT_WEAR && can_remove_row();
        const char *label = remove ? item_text("1002") : nullptr;
        if (!label || !*label)
            label = remove ? "Remove"
                           : menu_text(named && left[i].does == UI_MENU_POUCH_SAVE ? UI_MENU_POUCH_RENAME : left[i].does);
        x = key(x, KEYS, left[i].name, label, left[i].act);
    }
    if (v.find) return;
    auto each = [&](float r, int from, bool draw) {   // the keys from that one on; returns where they end
        for (int i = from; i < 5; i++) {
            const bool pose = right[i].does == UI_MENU_POUCH_POSE;
            if (pose && !inv_pose_count()) continue;
            r = key(r, KEYS, right[i].name, pose && i == 1 ? "" : menu_text(right[i].does), right[i].act, draw);
        }
        return r;
    };
    // the keys that explain themselves show for a moment only
    const float age = (plat_now_ns() - v.appeared) * 1e-9f, was = A;
    if (age > 5.5f) return;
    A *= std::clamp(5.5f - age, 0.f, 1.f);
    int from = 0;   // the first ones go when long words leave no room
    while (from < 3 && x + each(0, from, false) > 1232 + 30) from += from ? 2 : 1;
    each(fmaxf(x, 1232 + 30 - each(0, from, false)), from, true);
    A = was;
}

// The name of an outfit: letters for the pad and the mouse, while the keyboard types as well.
static void draw_name(uint64_t now) {
    hits.clear();   // nothing behind it takes a click
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(X0 * 2 + 1280 * S, Y0 * 2 + 720 * S), color(NIGHT, .5f));
    dl->AddRectFilled(at(330, 300), at(950, 672), color(NIGHT, .94f), 14 * S);
    say(362, 340, 20, DIM, menu_text(UI_MENU_POUCH_NAME));
    const float w = say(362, 384, 32, INK, v.name.c_str(), true, 0, 540);
    if (now / 500000000 % 2) dl->AddRectFilled(at(364 + fminf(w, 540), 358), at(366 + fminf(w, 540), 390), color(INK));
    dl->AddRectFilled(at(362, 398), at(918, 399.5f), color(INK, .35f));
    const bool capital = v.name.empty() || v.name.back() == ' ';
    auto one = [&](int k, float x, float y, float wide_, const char *words, float size) {
        const bool here = k == v.key;
        dl->AddRectFilled(at(x, y), at(x + wide_, y + 42), here ? color(INK) : color(INK, .1f), 7 * S);
        say(x + wide_ / 2, y + 28, size, here ? NIGHT : INK, words, true, .5f, wide_ - 10);
        hits.push_back({at(x, y), at(x + wide_, y + 42), 0, 0, HIT_KEY + k});
    };
    for (int k = 0; k < KEY_WORD_SPACE; k++) {
        const char c = letters[k], word[2] = {(char)(capital && c >= 'a' && c <= 'z' ? c + 'A' - 'a' : c), 0};
        one(k, 362 + k % 10 * 56.f, 414 + k / 10 * 48.f, 52, word, 22);
    }
    static const UiTextId words[] = {UI_MENU_POUCH_SPACE, UI_MENU_POUCH_ERASE, UI_MENU_POUCH_DONE, UI_MENU_POUCH_DELETE};
    const int n = v.fresh_set ? 3 : 4;
    const float step = 560.f / n;
    for (int i = 0; i < n; i++) one(KEY_WORD_SPACE + i, 362 + i * step, 612, step - 4, menu_text(words[i]), 18);
    float x = 48;
    x = key(x, KEYS, "B", menu_text(UI_MENU_POUCH_CANCEL), ARMOR_ACT_BACK);
    x = key(x, KEYS, "X", menu_text(UI_MENU_POUCH_ERASE), ARMOR_ACT_OUTFITS);
    key(x, KEYS, "Y", menu_text(UI_MENU_POUCH_DONE), ARMOR_ACT_FIND);
}

// The letters every text of the screen needs, so the game's font is read once.
static const std::set<unsigned> &all_letters(void) {
    static std::set<unsigned> all;
    static unsigned of = ~0u;
    static std::string lang;
    if (of == generation && lang == menu_text_lang()) return all;
    of = generation, lang = menu_text_lang();
    all.clear();
    for (unsigned c = ' '; c < 127; c++) all.insert(c);
    for (const ArmorPiece &pc : stock.pieces) {
        game_art::letters(all, pc.name);
        char buf[64], words[ARMOR_FX][48];
        for (int j = 0; j < pc.nfx; j++) game_art::letters(all, armor_fx_text(pc.fx[j], buf, sizeof buf));
        for (int n = armor_series_bonus(pc.series, words), j = 0; j < n; j++) game_art::letters(all, armor_fx_text(words[j], buf, sizeof buf));
    }
    for (const auto &g : stock.groups) game_art::letters(all, g.title.c_str());
    for (int id = UI_MENU_POUCH_ARMOR; id <= UI_MENU_SPLIT_FISHNET; id++) game_art::letters(all, menu_text((UiTextId)id));
    for (UiTextId id : {UI_MENU_SLOT_NONE, UI_MENU_WARDROBE_READ, UI_MENU_ARMOR_BONUS}) game_art::letters(all, menu_text(id));
    const char *remove = item_text("1002");
    game_art::letters(all, remove && *remove ? remove : "Remove");
    return all;
}

bool upload(const MenuTarget *t) {
    if (!stocked || stock.icons.empty()) return false;
    if (known_effects != generation) known_effects = generation, make_effects();
    if (v.built != generation) make_outfits(), make_lists("");
    if (!new_icons && menu_texture(MENU_TEX_ARMOR, t, nullptr, 0, 0, false)) return false;
    const uint64_t t0 = plat_now_ns();
    const int w = stock.across * stock.cell, h = (int)(stock.icons.size() / 4 / w);
    pictures = menu_texture(MENU_TEX_ARMOR, t, stock.icons.data(), w, h, new_icons);
    new_icons = false;
    if (pictures) rt_log("armor screen: preloaded GPU texture %dx%d in %.1f ms", w, h, (plat_now_ns() - t0) / 1e6);
    return pictures != VK_NULL_HANDLE;
}

void draw(const MenuTarget *t, bool looking) {
    const uint64_t now = plat_now_ns();
    const bool have = ready(t->width, t->height), fresh = v.opened != inv_armor_opened();
    const float dt = fresh ? 0 : (now - v.seen) * 1e-9f;
    v.seen = now;
    if (fresh) {
        v.opened = inv_armor_opened();
        v.pick = v.before = Names{}, v.outfits = v.find = false, v.naming = 0, v.effect = -1, v.appeared = now;
        for (int p = 0; p < ARMOR_PARTS; p++) v.rows[p].focus = p == v.row, v.rows[p].flipped = 0;
        inv_armor_query_clear();
        while (inv_armor_action()) {}
    }
    S = fminf(t->width / 1280.f, t->height / 720.f);
    X0 = (t->width - 1280 * S) * .5f, Y0 = (t->height - 720 * S) * .5f;
    char query[64];
    const bool typing = inv_armor_query(query);
    if (have) {
        if (known_effects != generation) known_effects = generation, make_effects();
        if (v.built != generation) make_outfits();
        for (int p = 0; p < ARMOR_PARTS; p++)   // a pick that is on for good now, or gone from the pouch
            if (const char *pick = v.pick.actor[p]; !strcmp(pick, ARMOR_LOOK_BARE) ? !worn().actor[p][0]
                                                                                   : !strcmp(pick, worn().actor[p]) || place(pick) < 0)
                v.pick.actor[p][0] = 0;
        make_lists(query);
        float cx, cy;
        if (inv_armor_click(&cx, &cy) && !looking) {
            const ImVec2 c(cx * t->width, cy * t->height);
            for (const Hit &h : hits)
                if (c.x >= h.a.x && c.x < h.b.x && c.y >= h.a.y && c.y < h.b.y) {
                    if (h.act >= HIT_TAB && h.act < HIT_TAB + 9) inv_armor_tab_want(h.act - HIT_TAB);
                    else if (h.act) act(h.act, now), make_lists(query);
                    else go(h.row, h.by, now);
                    break;
                }
        }
        while (int what = inv_armor_action()) {
            act(what, now);
            make_lists(query);
        }
    }
    inv_armor_back(v.find || v.outfits || v.naming);
    inv_armor_typing(v.naming);
    armor_preview_rows(v.pick.actor, v.outfits ? (int)ARMOR_PARTS : v.row);
    if (looking) return;

    dl = inv_draw_list();
    A = inv_alpha(now);
    refresh_prompts();
    start_page(false);
    game_art::wanted(t, S, all_letters());
    pictures = menu_texture(MENU_TEX_ARMOR, t, stock.icons.empty() ? nullptr : stock.icons.data(), stock.across * stock.cell,
                            stock.icons.empty() ? 0 : (int)(stock.icons.size() / 4 / (stock.across * stock.cell)), new_icons);
    new_icons = false;
    hits.clear();
    shade();
    draw_tabs(query);
    if (!v.naming) draw_keys();
    if (!have) {
        say(640, 640, 20, INK, menu_text(UI_MENU_WARDROBE_READ), false, .5f);
        return;
    }
    const float step = 1 - expf(-dt / .045f);
    for (int p = 0; p < ARMOR_PARTS; p++) v.rows[p].focus += ((p == v.row) - v.rows[p].focus) * step;
    draw_worn();
    if (v.outfits) draw_outfits(now);
    else {
        draw_lines();
        for (int p = 0; p < ARMOR_PARTS; p++) draw_row(p, now);
    }
    if (const uint64_t at_ns = inv_pose_chosen_ns(); at_ns && now - at_ns < 2000000000ull && !v.find && inv_pose_now()) {
        char pose[96];   // which one it is, for a moment
        snprintf(pose, sizeof pose, "%s %d / %d", menu_text(UI_MENU_POUCH_POSE), inv_pose_now(), inv_pose_count());
        say(640, 656, 20, INK, pose, false, .5f);
    }
    if (v.find) draw_find(query, typing);
    else draw_words();
    if (v.naming) draw_name(now);
}

}   // namespace armor_screen
