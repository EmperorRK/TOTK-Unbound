// The Achievements page, made of the menu's own rows, and the pop-up of an unlocked one: the toast's dark plate
// (menu_toast.cpp) with the game's picture of the thing beside two lines.
#include "ui/achievements_ui.h"

#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <algorithm>

#include "imgui.h"
#include "ui/menu_bg.h"
#include "ui/menu_toast.h"
#include "ui/option_rows.h"

extern "C" {
#include "achievements.h"
#include "cfg.h"
#include "item_pouch.h"
#include "launcher_report.h"
#include "platform/platform.h"
#include "ui_text.h"
}

// "Reward: <item>, <item>" with the names the game has for them, those of the bits in items; "" without any
static void reward_line(const char *words, int i, unsigned items, char *out, size_t cap) {
    char names[3 * 98] = "";
    const char *const *const item = ach_reward(i);
    for (int k = 0; item[k]; k++) {
        if (!(items >> k & 1)) continue;
        ItemData d;
        item_data(item[k], &d);
        const size_t n = strlen(names);
        snprintf(names + n, sizeof names - n, "%s%s", n ? ", " : "", d.name);
    }
    out[0] = 0;
    if (names[0]) snprintf(out, cap, words, names);
}

// ---- the page

static void date_of(int64_t at, char *out, size_t cap) {
    const time_t t = (time_t)at;
    struct tm day;
#ifdef _WIN32
    const bool ok = !localtime_s(&day, &t);
#else
    const bool ok = localtime_r(&t, &day) != nullptr;
#endif
    if (!ok || !strftime(out, cap, "%Y-%m-%d", &day)) snprintf(out, cap, "-");
}

static void row(int i) {
    const AchDef &d = ach_defs[i];
    AchState s;
    ach_state(i, &s);
    char id[64], value[64];
    snprintf(id, sizeof id, "##ach_%s", d.id);
    if (s.at) date_of(s.at, value, sizeof value);
    else if (s.held) snprintf(value, sizeof value, "%s", menu_text(UI_MENU_ACH_HELD));
    else snprintf(value, sizeof value, "%d / %d", s.progress, ach_target(i));
    char reward[400] = "";
    if (cfg_bool("TOTK_ACH_REWARDS")) reward_line(menu_text(UI_MENU_ACH_REWARD), i, ~0u, reward, sizeof reward);
    opt_text_row(id, menu_text(d.title), value, reward[0] ? reward : nullptr, menu_text(d.desc), false);
}

void tab_achievements(float scale) {
    static uint64_t sure_until;   // the second press of the reset counts until then
    opt_begin("##achievements", scale);
    opt_toggle("TOTK_ACHIEVEMENTS", UI_MENU_ACH_ON, UI_MENU_ACH_ON_DESC);
    if (cfg_bool("TOTK_ACHIEVEMENTS")) {
        opt_toggle("TOTK_ACH_SOUND", UI_MENU_ACH_SOUND, UI_MENU_ACH_SOUND_DESC);
        opt_toggle("TOTK_ACH_PAUSE_CHEATS", UI_MENU_ACH_PAUSE, UI_MENU_ACH_PAUSE_DESC);
        opt_toggle("TOTK_ACH_REWARDS", UI_MENU_ACH_REWARDS, UI_MENU_ACH_REWARDS_DESC);
        opt_toggle("TOTK_ACH_REPORT", UI_MENU_ACH_REPORT, UI_MENU_ACH_REPORT_DESC);
        char total[64];
        snprintf(total, sizeof total, menu_text(UI_MENU_ACH_OF), ach_unlocked(), ach_count);
        opt_text_row("##ach_total", menu_text(UI_MENU_ACH_TOTAL), total, ach_paused() ? menu_text(UI_MENU_ACH_PAUSED) : nullptr,
                     menu_text(UI_MENU_ACH_TOTAL_DESC), false);
        static const UiTextId groups[ACH_GROUPS] = {UI_MENU_ACH_GRP_STORY, UI_MENU_ACH_GRP_LIGHT, UI_MENU_ACH_GRP_EXPLORE, UI_MENU_ACH_GRP_COMBAT, UI_MENU_ACH_GRP_COLLECT};
        for (int g = 0; g < ACH_GROUPS; g++) {
            opt_group(groups[g]);
            for (int i = 0; i < ach_count; i++)
                if (ach_defs[i].group == g) row(i);
        }
        opt_group(UI_MENU_ACH_RESET);
        const uint64_t now = plat_now_ns();
        if (opt_button("##ach_reset", now < sure_until ? UI_MENU_ACH_RESET_SURE : UI_MENU_ACH_RESET, UI_MENU_ACH_RESET_DESC)) {
            if (now < sure_until) ach_reset(), sure_until = 0;
            else sure_until = now + 5000000000ull;
        }
    }
    opt_end();
}

// ---- the pop-up

namespace {
constexpr double SHOWN_S = 5, IN_S = 0.25, OUT_S = 0.5;
struct { bool on, new_icon; AchNote note; uint64_t since; } popup;
}   // namespace

bool ach_popup_live(void) {
    const uint64_t now = plat_now_ns();
    if (popup.on && (double)(now - popup.since) / 1e9 >= SHOWN_S) {
        if (popup.note.kind == ACH_NOTE_REPORTED) launcher_report_noticed();
        free(popup.note.icon);
        popup.note.icon = nullptr, popup.on = false;
    }
    if (!popup.on && ach_note_take(&popup.note)) {
        popup.on = popup.new_icon = true, popup.since = now;
        if ((popup.note.kind == ACH_NOTE_UNLOCKED || popup.note.kind == ACH_NOTE_FOUND) && cfg_bool("TOTK_ACH_SOUND")) ach_sound_play();
    }
    return popup.on;
}

void ach_popup_draw(const MenuTarget *t, float scale) {
    if (!ach_popup_live()) return;
    const AchNote &n = popup.note;
    char counted[400];
    const char *small = ui_text(UI_MENU_ACH_UNLOCKED), *big = "";
    if (n.kind == ACH_NOTE_UNLOCKED) {
        big = ui_text(ach_defs[n.n].title);
    } else if (n.kind == ACH_NOTE_FOUND) {
        snprintf(counted, sizeof counted, ui_text(UI_MENU_ACH_FOUND), n.n);
        big = counted, small = ui_text(UI_MENU_ACH_FOUND_WHERE);
    } else if (n.kind == ACH_NOTE_REWARD) {
        reward_line(ui_text(UI_MENU_ACH_REWARD), n.n, n.items, counted, sizeof counted);
        big = ui_text(ach_defs[n.n].title), small = counted;
    } else if (n.kind == ACH_NOTE_REWARDS) {
        snprintf(counted, sizeof counted, ui_text(UI_MENU_ACH_REWARD_MANY), n.n);
        big = counted, small = ui_text(UI_MENU_ACH_REWARD_WHERE);
    } else if (n.kind == ACH_NOTE_CHEST) {
        big = ui_text(UI_MENU_ACH_CHEST), small = ui_text(UI_MENU_ACH_CHEST_WHERE);
    } else {
        big = ui_text(UI_MENU_ACH_REPORTED), small = ui_text(UI_MENU_ACH_REPORTED_WHERE);
    }

    const double age = (double)(plat_now_ns() - popup.since) / 1e9;
    const float left = 1 - (float)std::clamp(age / IN_S, 0.0, 1.0), slide = left * left * left;   // quick, then settling
    const float strength = std::min(1 - slide, (float)std::clamp((SHOWN_S - age) / OUT_S, 0.0, 1.0));
    const auto faded = [&](int alpha) { return (int)((float)alpha * strength); };

    ImFont *const font = ImGui::GetFont();
    const float size_big = 1.25f * ImGui::GetFontSize(), size_small = ImGui::GetFontSize();
    const float border = 12 * scale, gap = 14 * scale, line_gap = 3 * scale;
    const VkDescriptorSet icon = n.icon ? menu_texture(MENU_TEX_ACHIEVEMENT, t, n.icon, ACH_ICON, ACH_ICON, popup.new_icon) : VK_NULL_HANDLE;
    popup.new_icon = false;
    const ImVec2 wide = font->CalcTextSizeA(size_big, FLT_MAX, 0, big), thin = font->CalcTextSizeA(size_small, FLT_MAX, 0, small);
    const float text_h = wide.y + line_gap + thin.y, picture = icon ? 1.15f * text_h : 0, inner = std::max(picture, text_h);
    const ImVec2 size(2 * border + (icon ? picture + gap : 0) + std::max(wide.x, thin.x), 2 * border + inner);
    const float top = (toast_live() ? 104 : 48) * scale;   // under a toast, which has the same place
    const ImVec2 plate(((float)t->width - size.x) / 2, top - slide * 16 * scale);

    ImDrawList *const dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(plate, ImVec2(plate.x + size.x, plate.y + size.y), IM_COL32(0, 0, 0, faded(190)), 6 * scale);
    float x = plate.x + border;
    if (icon) {
        const ImVec2 at(x, plate.y + (size.y - picture) / 2);
        dl->AddImage((ImTextureID)icon, at, ImVec2(at.x + picture, at.y + picture), ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, faded(255)));
        x += picture + gap;
    }
    const float y = plate.y + (size.y - text_h) / 2;
    dl->AddText(font, size_big, ImVec2(x, y), IM_COL32(255, 255, 255, faded(245)), big);
    dl->AddText(font, size_small, ImVec2(x, y + wide.y + line_gap), IM_COL32(205, 212, 214, faded(235)), small);
}
