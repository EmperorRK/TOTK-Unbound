#pragma once

#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <vector>
#include "armor_sets.h"
#include "pinyin.h"

namespace wardrobe {
struct Group {
    std::string key, title, search;
    std::vector<int> items;
    int best[ARMOR_PARTS] = {-1, -1, -1};
    bool complete() const { return best[0] >= 0 && best[1] >= 0 && best[2] >= 0; }
};

inline std::string fold(std::string text) {
    for (char &c : text)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return text;
}

// Match words independently. Prefer contiguous matches over abbreviations,
// then allow a single insertion, deletion or substitution for longer words.
inline int match_word(const std::string &text, const std::string &word) {
    auto exact = text.find(word);
    if (exact != std::string::npos) return exact == 0 ? 0 : 1;
    int best = 10000;
    for (size_t start = 0; start < text.size(); start++) {
        if (text[start] == word[0]) {
            size_t j = 0;
            for (size_t i = start; i < text.size() && i-start < word.size()+8; i++) {
                if (text[i] == word[j] && ++j == word.size()) {
                    best = std::min(best, 2 + int(i-start+1-word.size()));
                    break;
                }
            }
        }
        if (word.size() < 4 || (start && text[start-1] != ' ')) continue;
        size_t end = text.find(' ', start);
        if (end == std::string::npos) end = text.size();
        size_t len = end-start;
        if (len+1 < word.size() || word.size()+1 < len) continue;
        size_t i = start, j = 0;
        int errors = 0;
        while (i < end && j < word.size()) {
            if (text[i] == word[j]) { i++; j++; continue; }
            if (++errors > 1) break;
            if (len >= word.size()) i++;
            if (len <= word.size()) j++;
        }
        if (errors + (end-i) + (word.size()-j) <= 1) best = std::min(best, 5);
    }
    return best;
}

inline int match(const std::string &text, const std::string &query) {
    auto score_against = [](const std::string &hay, const std::string &q) {
        int score = 0;
        for (size_t i = q.find_first_not_of(' '); i != std::string::npos;) {
            size_t end = q.find(' ', i);
            score += match_word(hay, q.substr(i, end - i));
            if (score >= 10000 || end == std::string::npos) break;
            i = q.find_first_not_of(' ', end);
        }
        return score;
    };
    int score = score_against(text, query);
    if (score < 10000 || !pinyin_has_cjk(text.c_str())) return score;
    char expanded[1536];
    if (!pinyin_expand(text.c_str(), expanded, sizeof expanded)) return score;
    // Normalize ü -> v in query so both "lv" and "lü" match
    std::string pq;
    pq.reserve(query.size());
    for (size_t i = 0; i < query.size(); i++) {
        if ((unsigned char)query[i] == 0xC3 && i + 1 < query.size() &&
            ((unsigned char)query[i + 1] == 0xBC || (unsigned char)query[i + 1] == 0x9C)) {
            pq.push_back('v');
            i++;
        } else {
            pq.push_back(query[i]);
        }
    }
    int pscore = score_against(expanded, pq);
    return pscore < 10000 ? pscore + 1 : score;
}

// Suffixes are display hints only. Unknown slots still appear in the expanded list.
inline int slot(const char *actor) {
    const char *suffix = strrchr(actor, '_');
    if (!suffix) return -1;
    if (!strcmp(suffix, "_Head")) return ARMOR_HEAD;
    if (!strcmp(suffix, "_Upper")) return ARMOR_UPPER;
    if (!strcmp(suffix, "_Lower")) return ARMOR_LOWER;
    return -1;
}

// A name from the game's files as words: RedRibbon -> Red Ribbon.
inline std::string spaced(const std::string &word) {
    std::string result;
    for (char c : word) {
        if (c == '_') c = ' ';
        if (!result.empty() && c >= 'A' && c <= 'Z' && result.back() >= 'a' && result.back() <= 'z')
            result += ' ';
        result += c;
    }
    return result;
}

// The name of a piece to show. A mod can leave a piece's name text at the actor's name (Armor_RedRibbon1_Upper): that
// one becomes words, without the part and the number of its upgrade, which are shown beside it.
inline std::string shown_name(const char *name) {
    if (strncmp(name, "Armor_", 6)) return name;
    std::string word = name + 6;
    if (slot(name) >= 0) word.resize(word.rfind('_') == std::string::npos ? 0 : word.rfind('_'));
    while (!word.empty() && word.back() >= '0' && word.back() <= '9') word.pop_back();
    return word.empty() ? name : spaced(word);
}

// A shared whole-word prefix follows the active language and mod. Compare
// distinct slots so duplicate copies cannot turn an item name into a set name.
inline std::string title(const Group &g, const ArmorPiece *pieces) {
    std::string prefix;
    int count = 0;
    for (int i : g.best) {
        if (i < 0 || !pieces[i].name[0] || !strncmp(pieces[i].name, "Armor_", 6)) continue;
        std::string name = pieces[i].name;
        if (!count++) prefix = name;
        else {
            size_t j = 0;
            while (j < prefix.size() && j < name.size() && prefix[j] == name[j]) j++;
            prefix.resize(j);
        }
    }
    if (count > 1) {
        auto space = prefix.rfind(' ');
        if (space != std::string::npos && space > 1) {
            prefix.resize(space);
            if (prefix != "The" && prefix != "Of" && prefix != "Royal" && prefix != "Ancient")
                return prefix;
        }
    }
    const std::string result = spaced(g.title);
    // The Lightning Helm breaks the shared prefix of the Gerudo Royal pieces.
    if (result == "Thunder Helm" && count > 1)
        for (int p : {ARMOR_UPPER, ARMOR_LOWER})
            if (g.best[p] >= 0 && !strncmp(pieces[g.best[p]].name, "Gerudo Royal ", sizeof("Gerudo Royal ") - 1))
                return "Gerudo Royal";
    if (result == "Climb") return "Climbing";
    if (result == "Rito") return "Snowquill";
    if (result == "Desert Sand") return "Desert Voe";
    if (result == "Corrupted Ancient") return "Divine Helms";
    if (result == "Boko Set") return "Bokoblin";
    return result;
}

inline const char *piece_label(const Group &g, const char *name) {
    size_t n = g.title.size();
    if (n && !strncmp(name, g.title.c_str(), n) && name[n] == ' ' && name[n+1])
        return name + n + 1;
    return name;
}

inline std::vector<Group> group(const ArmorPouch &pouch, const ArmorPiece *pieces) {
    std::vector<Group> rows;
    for (int i = 0; i < pouch.count; i++) {
        const auto &pc = pieces[i];
        const char *actor = pouch.actor[i];
        bool series = *pc.series && strcmp(pc.series, "None") && strcmp(pc.series, "Default");
        std::string key = series ? std::string("s:") + pc.series : std::string("a:") + actor;
        auto it = std::find_if(rows.begin(), rows.end(), [&](const Group &g) { return g.key == key; });
        if (it == rows.end()) {
            rows.emplace_back();
            it = rows.end() - 1;
            it->key = key;
            it->title = series ? pc.series : pc.name;
        }
        it->items.push_back(i);
        it->search += std::string(" ") + actor + " " + pc.name + " " + pc.series;
        for (int j = 0; j < pc.nfx; j++) it->search += std::string(" ") + pc.fx[j];
        int p = pc.slot_tag ? pc.slot_tag - 1 : slot(actor);
        if (p >= 0 && (it->best[p] < 0 || pc.rank > pieces[it->best[p]].rank)) it->best[p] = i;
    }
    for (auto &row : rows) {
        if (row.key[0] == 's') row.title = title(row, pieces);
        row.search += " " + row.title;
    }
    std::sort(rows.begin(), rows.end(), [](const Group &a, const Group &b) { return a.title < b.title; });
    return rows;
}

// Distinct pieces in one slot of a group, keeping the highest-rank copy of each
// piece (same shown name). Preserves pouch order, with the group's primary
// piece for that slot first.
inline std::vector<int> slot_variants(const Group &g, const ArmorPouch &pouch, const ArmorPiece *pieces,
                                      int part, bool verified_slot = false) {
    struct Entry { std::string key; int index; };
    std::vector<Entry> seen;
    for (int i : g.items) {
        const ArmorPiece &pc = pieces[i];
        const int p = verified_slot ? pc.slot_tag - 1 : (pc.slot_tag ? pc.slot_tag - 1 : slot(pouch.actor[i]));
        if (p != part) continue;
        const std::string key = shown_name(pc.name[0] ? pc.name : pouch.actor[i]);
        auto it = std::find_if(seen.begin(), seen.end(), [&](const Entry &e) { return e.key == key; });
        if (it == seen.end()) seen.push_back({key, i});
        else if (pc.rank > pieces[it->index].rank) it->index = i;
    }
    std::vector<int> out;
    out.reserve(seen.size());
    for (const Entry &e : seen) out.push_back(e.index);
    auto best = std::find(out.begin(), out.end(), g.best[part]);
    if (best != out.end() && best != out.begin()) std::rotate(out.begin(), best, best + 1);
    return out;
}

// Every combination of distinct pieces for a multi-part group (at least two
// populated slots), starting with the primary (highest-rank) pieces and capped
// at `limit` outfits so a degenerate mod series cannot flood the list.
inline std::vector<std::array<int, ARMOR_PARTS>> variants(const Group &g, const ArmorPouch &pouch,
                                                          const ArmorPiece *pieces, bool verified_slot = false,
                                                          size_t limit = 16) {
    std::vector<int> opts[ARMOR_PARTS];
    int parts = 0;
    for (int p = 0; p < ARMOR_PARTS; p++) {
        opts[p] = slot_variants(g, pouch, pieces, p, verified_slot);
        if (!opts[p].empty()) parts++;
        else opts[p].push_back(-1);
    }
    std::vector<std::array<int, ARMOR_PARTS>> out;
    if (parts < 2 || limit == 0) return out;
    for (int h : opts[ARMOR_HEAD])
        for (int u : opts[ARMOR_UPPER])
            for (int l : opts[ARMOR_LOWER]) {
                out.push_back({h, u, l});
                if (out.size() >= limit) return out;
            }
    return out;
}
} // namespace wardrobe
