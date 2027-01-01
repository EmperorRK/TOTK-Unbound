// Which settings an update added or changed since the player last had the menu show them: the dots on rows, pages and tabs.
//
// seen-settings.txt next to the program lists every setting this player knows, with a fingerprint of its default and its
// choices. A setting of the table (cfg_meta_at) that is not in the list is new, whichever version brought it, and one whose
// fingerprint differs got another default or other choices. So a new row in cfg_table.c needs nothing else, and a player
// who skips versions sees all that came since. Without a list (a new install, or the first start of a version that keeps
// one) there is nothing to compare with: everything counts as known.
//
// A row counts as seen after it stood in view for a second. Its page and tab stop counting it then; the row keeps its dot
// until the player leaves the page, or nobody would find out what the dot was for. The caller reads and writes the file.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <map>
#include <string>
#include <string_view>
#include <unordered_map>

extern "C" {
#include "cfg.h"
}

enum class NewMark { None, Added, Changed };

class NewSettings {
public:
    static constexpr float kSeenAfter = 1.0f;   // seconds in view

    // file: the list as it was saved, empty for none. at: the table, cfg_meta_at but for the tests.
    void load(std::string_view file, const CfgMeta *(*at)(int) = cfg_meta_at) {
        known_.clear(), fresh_.clear();
        while (!file.empty()) {
            const size_t end = file.find('\n');
            read_line(std::string(file.substr(0, end)).c_str());
            file = end == file.npos ? std::string_view{} : file.substr(end + 1);
        }
        const bool first = known_.empty();
        for (int i = 0; const CfgMeta *m = at(i); i++) {
            const uint32_t print = fingerprint(*m);
            const auto it = known_.find(m->key);
            if (first) known_[m->key] = print;
            else if (it == known_.end()) fresh_[m->key] = {NewMark::Added, print};
            else if (it->second != print) fresh_[m->key] = {NewMark::Changed, print};
        }
        unsaved_ = first;
        version_++;
    }

    // The list to save. Settings that this version does not have stay in it, for a player who goes back and forth.
    std::string text() const {
        std::string out = "# The settings the menu has shown you. It marks the ones that are not listed here as new.\n";
        char print[16];
        for (const auto &[key, value] : known_) {
            snprintf(print, sizeof print, " %08x\n", (unsigned)value);
            out += key + print;
        }
        return out;
    }
    bool unsaved() const { return unsaved_; }
    void saved() { unsaved_ = false; }

    // Names as the rows have them: with or without TOTK_, and a key binding's cell ("WALK_KEY#0").
    NewMark mark(const char *key) const {   // the row's dot
        const Fresh *f = find(key);
        return f ? f->mark : NewMark::None;
    }
    bool due(const char *key) const {   // what its page counts
        const Fresh *f = find(key);
        return f && !f->seen;
    }
    bool none() const { return fresh_.empty(); }
    unsigned version() const { return version_; }   // another number: the pages count again

    // For each picture of the menu: the time it stands for, 0 while something covers the rows.
    void frame(float seconds) { seconds_ = seconds; }
    void in_view(const char *key) {
        Fresh *f = const_cast<Fresh *>(find(key));
        if (!f || f->seen || (f->shown += seconds_) < kSeenAfter) return;
        f->seen = true;
        known_[name_of(key)] = f->print;
        unsaved_ = true;
        version_++;
    }
    // The player turned to another page or closed the menu.
    void leave_page() {
        for (auto it = fresh_.begin(); it != fresh_.end();) it = it->second.seen ? fresh_.erase(it) : std::next(it);
    }

private:
    struct Fresh { NewMark mark; uint32_t print; float shown = 0; bool seen = false; };
    std::map<std::string, uint32_t> known_;
    std::unordered_map<std::string, Fresh> fresh_;
    float seconds_ = 0;
    unsigned version_ = 0;
    bool unsaved_ = false;

    static std::string name_of(const char *key) {
        if (!strncmp(key, "TOTK_", 5)) key += 5;
        return std::string(key, strcspn(key, "#"));
    }
    const Fresh *find(const char *key) const {
        if (fresh_.empty()) return nullptr;
        const auto it = fresh_.find(name_of(key));
        return it == fresh_.end() ? nullptr : &it->second;
    }
    static uint32_t fingerprint(const CfgMeta &m) {   // FNV-1a
        uint32_t h = 2166136261u;
        for (const char *s : {m.def, m.values ? m.values : ""}) {
            for (; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
            h = (h ^ '\n') * 16777619u;
        }
        return h;
    }
    void read_line(const char *line) {
        char key[64];
        unsigned print;
        if (sscanf(line, "%63[A-Z0-9_] %8x", key, &print) == 2) known_[key] = print;
    }
};

inline NewSettings g_new_settings;   // present path only, as the menu
