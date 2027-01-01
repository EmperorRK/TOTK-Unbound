// The colors of our inventory screens (runtime/ui/pouch_theme.h) without a game:
// clang -c -Iruntime runtime/menu_palette.c -o palette.o && clang++ -std=c++20 -Iruntime tests/pouch_theme_test.cpp palette.o -o <out> && <out>
#include "ui/pouch_theme.h"

#include <stdio.h>

#include <initializer_list>

using namespace pouch_theme;

static int failed;
static void check(bool ok, const char *what) {
    if (!ok) failed++, printf("FAILED: %s\n", what);
}
static bool same(const Theme &a, const Theme &b) {
    return a.ink == b.ink && a.dim == b.dim && a.low == b.low && a.accent == b.accent && a.more == b.more && a.less == b.less && a.page == b.page && a.veil == b.veil;
}

int main() {
    const uint32_t menu[MENU_PALETTE_SLOTS] = {0x101820, 1, 2, 3, 4, 0xEEF2F6, 6, 0xE0B050, 8, 9};
    check(same(pick("default", "", menu), DARK), "the default is the look from before");
    check(DARK.veil == 0, "the default leaves the world behind Link alone");
    check(same(pick(nullptr, nullptr, nullptr), DARK), "no setting");
    check(same(pick("custom", "", menu), DARK) && same(pick("custom", "ffffff,000000", menu), DARK) && same(pick("custom", "zz,1,2", menu), DARK),
          "custom without three good colors");

    const Theme l = pick("light", "", menu);
    check(l.light && !DARK.light, "light is light");
    for (unsigned c : {l.ink, l.dim, l.accent, l.more, l.less}) check(contrast(c, l.page) >= 4.5f, "light: text of any kind can be read");
    for (unsigned c : {0xE0A03Cu, 0xA99CF5u, 0x3CBFA6u, 0xFF8A66u}) {
        check(contrast(readable(l, c), l.page) >= 3, "light: the weapon signs show");
        check(readable(DARK, c) == c, "the default keeps the weapon signs' colors");
    }
    const Theme m = pick("menu", "", menu);
    check(m.page == menu[0] && m.ink == menu[5] && m.accent == menu[7] && m.veil > 0, "the settings menu's colors");
    const Theme own = pick("custom", "#FFFFFF, 000000,ff0000", menu);
    check(own.page == 0xFFFFFF && own.ink == 0 && own.accent == 0xFF0000 && own.light, "three colors of one's own");
    check(mix(0x000000, 0xFFFFFF, .5f) == 0x808080 && mix(0x123456, 0xABCDEF, 0) == 0x123456, "mix");
    printf("pouch theme: %s\n", failed ? "FAILED" : "ok");
    return failed != 0;
}
