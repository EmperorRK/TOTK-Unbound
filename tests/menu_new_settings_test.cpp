// The marks on settings an update brought (ui/new_settings.h), from one version of the game to the next.
#include "ui/new_settings.h"

#include <vector>

#include "menu_parts_check.h"

static std::vector<CfgMeta> g_table;
static const CfgMeta *at(int i) { return i < (int)g_table.size() ? &g_table[i] : nullptr; }

static const CfgMeta kFog = {"FOG", "100", "0..400", 1, nullptr}, kLang = {"LANG", "", "ja|en", 0, nullptr},
                     kWalk = {"WALK_KEY", "c", nullptr, 1, nullptr}, kClip = {"CLIP", "0", "0|1", 1, nullptr};

static std::string start(NewSettings &s, const std::string &file, std::vector<CfgMeta> table) {
    g_table = std::move(table);
    s.load(file, at);
    return s.text();
}

static void look(NewSettings &s, const char *key, float seconds) {
    s.frame(seconds);
    s.in_view(key);
}

static void first_start(void) {
    NewSettings s;
    const std::string file = start(s, "", {kFog, kLang});
    CHECK(s.none() && s.unsaved() && s.mark("TOTK_FOG") == NewMark::None);
    s.saved();
    CHECK(start(s, file, {kFog, kLang}) == file && s.none() && !s.unsaved());
    start(s, "no list\r\n\r\n", {kFog, kLang});   // not one of ours: as if there were none
    CHECK(s.none() && s.unsaved());
}

static void update(void) {
    NewSettings s;
    std::string file = start(s, "", {kFog, kLang});
    // two versions later, the one between never started
    CfgMeta lang = kLang, fog = kFog;
    lang.values = "ja|en|ar";
    start(s, file, {kFog, kWalk, lang, kClip});
    CHECK(s.mark("TOTK_CLIP") == NewMark::Added && s.mark("TOTK_LANG") == NewMark::Changed && s.mark("TOTK_FOG") == NewMark::None);
    CHECK(s.mark("WALK_KEY#0") == NewMark::Added && s.due("WALK_KEY#0"));   // the name a key binding's row has
    CHECK(s.mark("##reset") == NewMark::None && !s.unsaved());

    // seen after a second in view, which need not be in one piece, and not while something covers the rows
    look(s, "TOTK_CLIP", 0.6f);
    look(s, "TOTK_CLIP", 0);
    CHECK(s.due("TOTK_CLIP"));
    const unsigned before = s.version();
    look(s, "TOTK_CLIP", 0.6f);
    CHECK(!s.due("TOTK_CLIP") && s.mark("TOTK_CLIP") == NewMark::Added && s.unsaved() && s.version() != before);
    s.leave_page();
    CHECK(s.mark("TOTK_CLIP") == NewMark::None && s.mark("TOTK_LANG") == NewMark::Changed);

    // what was not seen is still marked at the next start, what was seen is not
    file = s.text();
    start(s, file, {kFog, kWalk, lang, kClip});
    CHECK(s.mark("TOTK_CLIP") == NewMark::None && s.mark("TOTK_LANG") == NewMark::Changed && s.due("TOTK_WALK_KEY"));
    look(s, "TOTK_LANG", 2);
    look(s, "WALK_KEY#0", 2);
    s.leave_page();
    CHECK(s.none());

    // another default is a change; an older version in between forgets nothing
    file = s.text();
    CHECK(start(s, file, {kFog}) == file && s.none());
    fog.def = "80";
    start(s, file, {fog, kWalk, lang, kClip});
    CHECK(s.mark("TOTK_FOG") == NewMark::Changed && s.mark("TOTK_CLIP") == NewMark::None);

    std::string crlf;   // a file saved again by an editor
    for (char c : file) crlf += c == '\n' ? std::string("\r\n") : std::string(1, c);
    CHECK(start(s, crlf, {kFog, kWalk, lang, kClip}) == file && s.none());
}

int main() {
    first_start();
    update();
    return checked();
}
