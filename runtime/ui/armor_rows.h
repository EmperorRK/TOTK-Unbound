// The rules of the armor screen (armor_screen.cpp) without anything drawn: rows that run in a circle around Link, the
// pieces tried on, and the outfits made of them. tests/armor_rows_test.cpp checks them.
#pragma once
#include <algorithm>
#include <string.h>
#include <string>
#include <vector>

#include "armor_look.h"
#include "armor_sets.h"

namespace armor_rows {

struct Names { char actor[ARMOR_PARTS][ARMOR_ACTOR] = {}; };   // "" leaves a part as worn, ARMOR_LOOK_BARE takes it off

struct Outfit {
    std::string title, search;
    Names wear;
    int set = -1;   // the number of the saved set, -1: a series
    bool bare[ARMOR_PARTS] = {};   // a part the saved set leaves empty
    std::string series;   // empty for saved sets
};

// An effect as the screen shows it: its words, its sign (game_art's number) and how many of the pieces give it.
struct Effect {
    std::string text;
    int sign, level = 1;
};

// Adds one piece's effects to those of the pieces before it. A piece that names an effect twice gives it once, and the
// game counts at most three levels.
inline void add_effects(std::vector<Effect> &all, const std::vector<Effect> &piece) {
    auto find = [](std::vector<Effect> &in, const std::string &text) {
        return std::find_if(in.begin(), in.end(), [&](const Effect &o) { return o.text == text; });
    };
    std::vector<Effect> once;
    for (const Effect &e : piece)
        if (find(once, e.text) == once.end()) once.push_back(e);
    for (const Effect &e : once) {
        const auto had = find(all, e.text);
        if (had == all.end()) all.push_back(e);
        else had->level = std::min(had->level + e.level, 3);
    }
}

// Which effects keep their words in a line of that room: the last ones with a sign go down to the sign alone until the
// rest fits. words and signs are the widths of each effect with its words and as a sign alone, 0 for one without a sign,
// which always keeps its words. Returns the width of the line.
inline float fit(const std::vector<float> &words, const std::vector<float> &signs, float room, std::vector<bool> &named) {
    float need = 0;
    for (float w : words) need += w;
    named.assign(words.size(), true);
    for (size_t i = words.size(); i-- > 0 && need > room;)
        if (signs[i] > 0) named[i] = false, need += signs[i] - words[i];
    return need;
}

// Where a flip of `by` places leads in a circle of n; at -1: the piece in hand is not in the circle, so the first flip to
// the right reaches its first piece and the first to the left its last. -1 when the circle is empty.
inline int flip(int n, int at, int by) {
    if (n <= 0) return -1;
    if (at < 0 && by > 0) by--;
    return (((at < 0 ? 0 : at) + by) % n + n) % n;
}

// The piece drawn k places from Link, at most `most` on each side; -1 for none. A short circle shows every piece once.
inline int beside(int n, int at, int k, int most) {
    const int others = at < 0 ? n : n - 1, right = std::min(most, (others + 1) / 2), left = std::min(most, others / 2);
    return !k || k > right || -k > left ? -1 : flip(n, at, k);
}

inline bool same(const Names &a, const Names &b) {
    for (int p = 0; p < ARMOR_PARTS; p++)
        if (strcmp(a.actor[p], b.actor[p])) return false;
    return true;
}

// A focuses Wear when any change is being tried on. Otherwise the actual worn
// piece in the focused row can be removed, not a filtered-out or empty row.
inline bool can_remove(const Names &worn, const Names &pick, int part, const char *actor, bool outfits) {
    return !outfits && part >= 0 && part < ARMOR_PARTS && actor && *actor &&
           same(pick, Names{}) && !strcmp(worn.actor[part], actor);
}

// The A that put a piece on is often pressed twice: for a moment after it, A takes nothing off.
constexpr uint64_t REMOVE_AFTER_NS = 700000000;
inline bool settled(uint64_t wear_ns, uint64_t now) { return !wear_ns || now - wear_ns >= REMOVE_AFTER_NS; }

// What Link has on with the picks over his own clothes.
inline Names shown(const Names &worn, const Names &pick) {
    Names out = worn;
    for (int p = 0; p < ARMOR_PARTS; p++)
        if (!strcmp(pick.actor[p], ARMOR_LOOK_BARE)) memset(out.actor[p], 0, ARMOR_ACTOR);
        else if (pick.actor[p][0]) memcpy(out.actor[p], pick.actor[p], ARMOR_ACTOR);
    return out;
}

// Tries a piece on; the one Link wears is no pick. A costume dresses all three parts, so it goes with no other pick.
template <class Costume> void choose(Names &pick, const Names &worn, int part, const char *actor, Costume is_costume) {
    for (int p = 0; p < ARMOR_PARTS; p++)
        if (p != part && (is_costume(actor) || is_costume(pick.actor[p]))) pick.actor[p][0] = 0;
    memset(pick.actor[part], 0, ARMOR_ACTOR);
    if (strcmp(actor, worn.actor[part])) strncpy(pick.actor[part], actor, ARMOR_ACTOR - 1);
}

// The picks of an outfit: its pieces, without those Link has on already. A saved outfit is worn as it was saved, so what
// Link has on in a part it leaves empty comes off. A part whose piece is gone, or that a series lacks, stays as worn.
inline Names picks_of(const Outfit &o, const Names &worn) {
    Names pick = o.wear;
    for (int p = 0; p < ARMOR_PARTS; p++)
        if (!strcmp(pick.actor[p], worn.actor[p])) pick.actor[p][0] = 0;
        else if (!pick.actor[p][0] && o.bare[p]) strcpy(pick.actor[p], ARMOR_LOOK_BARE);
    return pick;
}

// Keep an exact selection, including a saved outfit with the same pieces as a series.
// For a mix, -1 puts the first visible outfit on the right. Rotate the circle so
// that one step reaches the matching series, even if its pieces have more stars.
inline int outfit_position(const std::vector<Outfit> &all, std::vector<int> &circle, int kept,
                           const Names &worn, const Names &pick, const char *const series[ARMOR_PARTS]) {
    int exact = -1;
    for (int i = 0; i < (int)circle.size(); i++) {
        const int id = circle[i];
        if (same(picks_of(all[id], worn), pick) && (exact < 0 || id == kept)) exact = i;
    }
    if (exact >= 0) return exact;
    for (auto it = circle.begin(); it != circle.end(); ++it) {
        const Outfit &o = all[*it];
        if (o.set >= 0 || o.series.empty()) continue;
        int matches = 0;
        for (int p = 0; p < ARMOR_PARTS; p++)
            if (o.wear.actor[p][0] && series[p] && o.series == series[p]) matches++;
        if (matches >= 2) {
            std::rotate(circle.begin(), it, circle.end());
            break;
        }
    }
    return -1;
}

// A name no other outfit has: the same one gets a number. `set` is the one being named.
inline std::string unique(const std::vector<Outfit> &all, const std::string &name, int set) {
    auto taken = [&](const std::string &s) {
        return std::any_of(all.begin(), all.end(), [&](const Outfit &o) { return o.set >= 0 && o.set != set && o.title == s; });
    };
    if (!taken(name)) return name;
    for (int n = 2;; n++)
        if (const std::string s = name + " " + std::to_string(n); !taken(s)) return s;
}

// The outfit Link shows now: every piece it has is on. -1 when it is none of them.
inline int find(const std::vector<Outfit> &all, const Names &on) {
    for (int i = 0; i < (int)all.size(); i++) {
        bool is = true;
        for (int p = 0; p < ARMOR_PARTS; p++) is = is && (!all[i].wear.actor[p][0] || !strcmp(all[i].wear.actor[p], on.actor[p]));
        if (is) return i;
    }
    return -1;
}

// What the screen says about a piece that comes apart.
struct Split {
    int split = -1;       // armor_split, -1: nothing to say
    int on = -1;          // the part whose piece it is
    bool hidden = false;  // another piece Link shows hides it now
};

// The piece in hand comes first: a split of its own that is hidden now, then one it hides on another piece, then one of
// its own that is whole. part ARMOR_PARTS, a whole outfit: any split hidden now. A costume is all three parts at once, so
// what Link wears under it counts for nothing.
template <class Costume> Split split_of(const ArmorPiece (&pc)[ARMOR_PARTS], const Names &on, int part, Costume is_costume) {
    Split own, other;
    for (int p = 0; p < ARMOR_PARTS; p++)
        if (is_costume(on.actor[p])) return own;
    for (int i = 0; armor_split(i); i++) {
        const uint64_t bit = 1ull << i % 64;
        for (int p = 0; p < ARMOR_PARTS; p++) {
            if (!(pc[p].splits[i / 64] & bit)) continue;
            int by = -1;
            for (int q = 0; q < ARMOR_PARTS; q++)
                if (q != p && pc[q].hides[i / 64] & bit) by = q;
            if (p == part && !own.hidden && (own.split < 0 || by >= 0)) own = {i, p, by >= 0};
            else if (by >= 0 && other.split < 0 && (by == part || part == ARMOR_PARTS)) other = {i, p, true};
        }
    }
    return own.hidden || other.split < 0 ? own : other;
}

}   // namespace armor_rows
