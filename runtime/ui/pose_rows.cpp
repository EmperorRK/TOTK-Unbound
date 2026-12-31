// The Poses page's rows (Camera): the animation player's list, its controls and the expressions (anim_player.c).
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#include "imgui.h"
#include "ui/menu.h"
#include "ui/menu_bg.h"
#include "ui/option_rows.h"
#include "ui/pose_favorites_io.h"

extern "C" {
#include "anim_player.h"
#include "armor_sets.h"
#include "cfg.h"
#include "platform/platform.h"
#include "ui_text.h"
#include "zgw_play.h"
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
}

static void request_pose_drawer();

static bool has_word(const char *name, const char *word) {
    size_t n = strlen(word);
    for (; *name; name++)
        if (!strncasecmp(name, word, n)) return true;
    return !n;
}

static size_t first_word(const char *name) { return strcspn(name, "_"); }

void rows_poses(void) {
    if (!anim_available()) return;
    static unsigned seen_body, seen_face;
    static bool listed;
    static std::vector<std::string> kinds;      // the first words several names share, with how many
    static std::vector<const char *> shown;     // the names the kind and the typed text leave
    static int kind, sel, face;
    static char typed[48];
    static std::string chosen;

    const char *const *names, *const *faces;
    unsigned gen, face_gen;
    int n = anim_names(ANIM_BODY, &names, &gen);
    const int nf = anim_names(ANIM_FACE, &faces, &face_gen);
    bool again = !listed || gen != seen_body;
    if (again) {
        listed = true, seen_body = gen;
        kinds.assign(1, menu_text(UI_MENU_ANIM_KIND_ALL));
        kind = 0;
        for (int i = 0, from = 0; i < n; i++) {
            const size_t w = first_word(names[i]);
            if (i + 1 < n && first_word(names[i + 1]) == w && !strncasecmp(names[i], names[i + 1], w)) continue;
            if (i - from >= 3) kinds.emplace_back(names[i], w);
            from = i + 1;
        }
    }
    AnimStatus body, look;
    anim_status(ANIM_BODY, &body);
    anim_status(ANIM_FACE, &look);

    opt_group(UI_MENU_ANIM_GRP_PLAY);
    std::vector<const char *> kind_names;
    for (const std::string &k : kinds) kind_names.push_back(k.c_str());
    const int kind_was = kind;
    if (opt_pick_text("##anim_kind", menu_text(UI_MENU_ANIM_KIND), kind_names.data(), (int)kind_names.size(), &kind,
                      menu_text(UI_MENU_ANIM_KIND_DESC)) || kind != kind_was)
        typed[0] = 0, again = true;   // a chosen kind shows whole
    static char entry[48];
    if (opt_typed_row("##anim_find", UI_MENU_ANIM_FIND, UI_MENU_ANIM_FIND_DESC, typed, OPT_ACCEPT_NAME "_", entry,
                      sizeof entry)) {
        snprintf(typed, sizeof typed, "%s", entry);
        again = true;
    }
    if (again) {
        shown.clear();
        sel = 0;
        for (int i = 0; i < n; i++) {
            const std::string &k = kinds[(size_t)kind];
            if (kind && (first_word(names[i]) != k.size() || strncasecmp(names[i], k.c_str(), k.size()))) continue;
            if (!has_word(names[i], typed)) continue;
            if (chosen == names[i]) sel = (int)shown.size();
            shown.push_back(names[i]);
        }
    }
    const char *none = menu_text(n ? UI_MENU_ANIM_NOT_FOUND : UI_MENU_ANIM_NO_SAVE);
    static char count[48];
    snprintf(count, sizeof count, "%d / %d", shown.empty() ? 0 : sel + 1, (int)shown.size());
    const int was = sel;
    const bool any = !shown.empty();
    if (!any) opt_disable_next(n ? UI_MENU_ANIM_NOT_FOUND : UI_MENU_ANIM_NO_SAVE);
    const bool picked = opt_pick_text("##anim_pick", menu_text(UI_MENU_ANIM_PICK), any ? shown.data() : &none,
                                      any ? (int)shown.size() : 1, &sel, menu_text(UI_MENU_ANIM_PICK_DESC), count);
    if (any) chosen = shown[(size_t)sel];
    if (any && (picked || (sel != was && body.name[0]))) anim_play(ANIM_BODY, chosen.c_str());
    if (!any) opt_disable_next(n ? UI_MENU_ANIM_NOT_FOUND : UI_MENU_ANIM_NO_SAVE);
    if (opt_button("##anim_play", UI_MENU_ANIM_PLAY, UI_MENU_ANIM_PLAY_DESC) && any) anim_play(ANIM_BODY, chosen.c_str());
    if (!body.name[0]) opt_disable_next(UI_MENU_ANIM_NOTHING_PLAYS);
    if (opt_button("##anim_stop", UI_MENU_ANIM_STOP, UI_MENU_ANIM_STOP_DESC, body.name)) anim_stop(ANIM_BODY);
    opt_toggle("TOTK_ANIM_LOOP", UI_MENU_ANIM_LOOP, UI_MENU_ANIM_LOOP_DESC);
    opt_slider("TOTK_ANIM_SPEED", UI_MENU_ANIM_SPEED, 10, 300, UI_MENU_ANIM_SPEED_DESC, 5, "%.0f %%");
    if (!body.name[0]) opt_disable_next(UI_MENU_ANIM_NOTHING_PLAYS);
    if (opt_toggle_text("##anim_pause", menu_text(UI_MENU_ANIM_PAUSE), menu_text(UI_MENU_ANIM_PAUSE_DESC), body.paused != 0))
        anim_pause(!body.paused);
    if (!body.name[0]) opt_disable_next(UI_MENU_ANIM_NOTHING_PLAYS);
    float frame = body.frame;
    if (opt_slider_text("##anim_frame", menu_text(UI_MENU_ANIM_FRAME), &frame, -1, 0, body.frames > 1 ? body.frames : 1,
                        menu_text(UI_MENU_ANIM_FRAME_DESC), 1, "%.0f"))
        anim_set_frame(frame);
    if (!any) opt_disable_next(n ? UI_MENU_ANIM_NOT_FOUND : UI_MENU_ANIM_NO_SAVE);
    if (opt_button("##anim_favorite", UI_MENU_ANIM_FAVORITE, UI_MENU_ANIM_FAVORITE_DESC, cfg_value("TOTK_ANIM_FAVORITE")) && any) {
        cfg_set("TOTK_ANIM_FAVORITE", chosen.c_str());
        opt_save_soon();
    }

    if (!*cfg_value("TOTK_ANIM_FAVORITE")) opt_disable_next(UI_ANIM_NO_FAVORITE);
    else if (cfg_from_env("TOTK_ANIM_FAVORITE")) opt_disable_next(UI_MENU_SET_BY_ENV);
    if (opt_button("##anim_clear_favorite", UI_MENU_ANIM_FAVORITE_CLEAR, UI_MENU_ANIM_FAVORITE_CLEAR_DESC))
        if (!cfg_from_env("TOTK_ANIM_FAVORITE")) { cfg_set("TOTK_ANIM_FAVORITE", ""); opt_save_soon(); }

    // The game's own first, then every expression; choosing one shows it at once
    static std::vector<const char *> face_names;
    if (face_names.empty() || face_gen != seen_face || (int)face_names.size() != nf + 1) {
        seen_face = face_gen;
        face_names.assign(1, menu_text(UI_MENU_ANIM_FACE_GAME));
        face_names.insert(face_names.end(), faces, faces + nf);
    }
    face_names[0] = menu_text(UI_MENU_ANIM_FACE_GAME);
    if (face >= (int)face_names.size() || (face && strcmp(face_names[(size_t)face], look.name))) {
        face = 0;
        for (int i = 0; look.name[0] && i < nf; i++)
            if (!strcmp(faces[i], look.name)) face = i + 1;
    }
    const int face_was = face;
    if (!nf) opt_disable_next(UI_MENU_ANIM_NO_SAVE);
    const bool face_picked = opt_pick_text("##anim_face", menu_text(UI_MENU_ANIM_FACE), face_names.data(),
                                           (int)face_names.size(), &face, menu_text(UI_MENU_ANIM_FACE_DESC));
    if (nf && (face_picked || face != face_was)) {
        if (face) anim_play(ANIM_FACE, face_names[(size_t)face]);
        else anim_stop(ANIM_FACE);
    }
    opt_toggle("TOTK_ANIM_NO_IDLE", UI_MENU_ANIM_NO_IDLE, UI_MENU_ANIM_NO_IDLE_DESC);

    if (!zgw_poses_available()) return;
    opt_group(UI_MENU_GRP_ZGW_POSES);
    if (opt_button("##zgw_pose_manage", UI_MENU_ZGW_FAVORITES_MANAGE, UI_MENU_ZGW_FAVORITES_MANAGE_DESC))
        request_pose_drawer();
}

// A persistent, shared drawer: unlike the game's normal single-choice drawers, toggling and ordering do not dismiss it.
namespace {
bool drawer_open, drawer_request;
int drawer_close_frame = -1, drawer_tab;
constexpr int IconSide = 96, IconCols = 8;
struct PoseIcons {
    std::vector<unsigned char> rgba;
    std::vector<uint8_t> valid;
    int count{}, height{};
    bool changed{};
} icons;

// Decode Pose Wheel BNTX icons on a background worker thread so opening the drawer never stalls the render thread.
struct PoseIconJob {
    std::vector<std::string> ids;
    std::vector<unsigned char> rgba;
    std::vector<uint8_t> valid;
    int count{}, height{};
} icon_staging;
std::atomic<int> icon_job{0};   // 0 idle, 1 worker decoding, 2 ready to swap

void decode_pose_icons_worker(void *) {
    const int count = icon_staging.count;
    const int height = ((count + IconCols - 1) / IconCols) * IconSide;
    const int pitch = IconCols * IconSide * 4;
    icon_staging.height = height;
    icon_staging.rgba.assign((size_t)pitch * height, 0);
    icon_staging.valid.assign((size_t)count, 0);
    for (int i = 0; i < count; i++) {
        char name[64];
        snprintf(name, sizeof name, "ZGW_PoseWheel_Body_%s", icon_staging.ids[(size_t)i].c_str());
        unsigned char *tile = icon_staging.rgba.data() + (size_t)(i / IconCols * IconSide) * pitch + (i % IconCols * IconSide * 4);
        icon_staging.valid[(size_t)i] = armor_icon(name, tile, pitch, IconSide) != 0;
    }
    icon_job.store(2, std::memory_order_release);
}

void ensure_pose_icons(int count) {
    if (icon_job.load(std::memory_order_acquire) == 2) {
        icons.rgba = std::move(icon_staging.rgba);
        icons.valid = std::move(icon_staging.valid);
        icons.count = icon_staging.count;
        icons.height = icon_staging.height;
        icons.changed = true;
        icon_staging.ids.clear();
        icon_job.store(0, std::memory_order_release);
    }
    if (count == icons.count || count <= 0 || icon_job.load(std::memory_order_acquire) != 0) return;
    icon_staging.ids.clear();
    icon_staging.ids.reserve((size_t)count);
    for (int i = 0; i < count; i++) icon_staging.ids.emplace_back(zgw_pose_catalog_id(i));
    icon_staging.count = count;
    icon_job.store(1, std::memory_order_release);
    if (!plat_thread_spawn(decode_pose_icons_worker, nullptr, "pose icons", 0)) decode_pose_icons_worker(nullptr);
}

void center_x(float width) {
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.f, (ImGui::GetContentRegionAvail().x - width) * .5f));
}
void pose_icon(VkDescriptorSet tex, int i, float side) {
    center_x(side);
    if (!tex || i < 0 || i >= (int)icons.valid.size() || !icons.valid[(size_t)i]) {
        ImGui::BeginGroup();
        ImGui::TextDisabled("%s", menu_text(icon_job.load(std::memory_order_acquire) == 1 ? UI_MENU_ZGW_FAVORITES_LOADING
                                                                                           : UI_MENU_ZGW_FAVORITES_MISSING));
        ImGui::TextUnformatted(zgw_pose_catalog_id(i));
        ImGui::Dummy(ImVec2(1, std::max(0.f, side - ImGui::GetTextLineHeightWithSpacing() * 2)));
        ImGui::EndGroup();
        return;
    }
    float u = (float)(i % IconCols) / IconCols, v = (float)(i / IconCols * IconSide) / icons.height;
    ImGui::Image((ImTextureID)tex, ImVec2(side, side), ImVec2(u, v),
                 ImVec2(u + 1.f / IconCols, v + (float)IconSide / icons.height));
}
const char *member_key(int inv) { return inv ? "TOTK_ZGW_INVENTORY_POSES" : "TOTK_ZGW_POSES"; }
const char *sort_key(int inv) { return inv ? "TOTK_ZGW_INVENTORY_POSE_ORDER" : "TOTK_ZGW_POSE_ORDER"; }
void checkbox_rank(int inv, int i, const int *rank) {
    const char *id = zgw_pose_catalog_id(i);
    bool was = zgw_pose_is_selected(inv, id);
    char label[192];
    const char *name = menu_text(inv ? UI_MENU_ZGW_FAVORITES_INVENTORY : UI_MENU_ZGW_FAVORITES_EXPLORATION);
    if (was) snprintf(label, sizeof label, "%s #%d###tag%d", name, rank[i], inv);
    else snprintf(label, sizeof label, "%s###tag%d", name, inv);
    ImGui::BeginDisabled(cfg_from_env(member_key(inv)) != 0);
    if (ImGui::Checkbox(label, &was)) { zgw_pose_select(inv, id, was); opt_save_soon(); }
    ImGui::EndDisabled();
}
void inventory_option(const char *key, UiTextId label, UiTextId desc) {
    const bool available = zgw_inventory_favorites_active() != 0;
    bool on = available && cfg_bool(key) != 0;
    ImGui::BeginDisabled(!available || cfg_from_env(key) != 0);
    if (ImGui::Checkbox(menu_text(label), &on)) { cfg_set(key, on ? "1" : "0"); opt_save_soon(); }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", menu_text(desc));
    ImGui::EndDisabled();
}
void browse_poses(VkDescriptorSet tex, int n, float scale) {
    int rank[2][ZGW_POSES_MAX] = {};
    uint8_t order[ZGW_POSES_MAX];
    for (int inv = 0; inv < 2; inv++) {
        const int k = zgw_pose_ordered(inv, 1, order);
        for (int j = 0; j < k; j++) rank[inv][order[j]] = j + 1;
    }
    const float room = ImGui::GetContentRegionAvail().x;
    const int cols = std::clamp((int)(room / (143 * scale)), 1, 4);
    if (ImGui::BeginTable("##pose_grid", cols, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchSame)) {
        // Explicit rows and identical frame padding: the first cell must not inherit a different text baseline.
        for (int i = 0; i < n; i++) {
            if (i % cols == 0) ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(i % cols);
            ImGui::PushID(i);
            ImGui::AlignTextToFramePadding();
            const char *id = zgw_pose_catalog_id(i);
            center_x(ImGui::CalcTextSize(id).x);
            ImGui::TextUnformatted(id);
            const float side = std::min(ImGui::GetContentRegionAvail().x, 82 * scale);
            pose_icon(tex, i, side);
            checkbox_rank(0, i, rank[0]);
            checkbox_rank(1, i, rank[1]);
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
}
void order_poses(VkDescriptorSet tex, int inv, float scale) {
    uint8_t order[ZGW_POSES_MAX];
    const int n = zgw_pose_ordered(inv, 1, order);
    if (!n) { ImGui::TextWrapped("%s", menu_text(UI_MENU_ZGW_FAVORITES_EMPTY)); return; }
    ImGui::TextWrapped("%s", menu_text(UI_MENU_ZGW_FAVORITES_REORDER));
    const bool locked = cfg_from_env(sort_key(inv)) != 0;
    ImGui::BeginDisabled(locked);
    if (ImGui::Button(menu_text(UI_MENU_ZGW_FAVORITES_RESET_ORDER))) { zgw_pose_reset_order(inv); opt_save_soon(); }
    ImGui::EndDisabled();
    int from = -1, to = -1;
    const float side = 60 * scale;
    const float row_h = std::max(side, 2 * ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y);
    if (ImGui::BeginTable("##order", 4, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("##rank", ImGuiTableColumnFlags_WidthFixed, 36 * scale);
        ImGui::TableSetupColumn("##icon", ImGuiTableColumnFlags_WidthFixed, 68 * scale);
        ImGui::TableSetupColumn("##name", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("##buttons", ImGuiTableColumnFlags_WidthStretch);
        for (int j = 0; j < n; j++) {
            const int i = order[j];
            ImGui::PushID(i);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            const float row_y = ImGui::GetCursorPosY();
            auto align = [&](float h) { ImGui::SetCursorPosY(row_y + std::max(0.f, (row_h - h) * .5f)); };
            align(ImGui::GetFrameHeight());
            char rank[24]; snprintf(rank, sizeof rank, "%d###rank", j + 1);
            ImGui::BeginDisabled(locked);
            ImGui::Button(rank, ImVec2(-1, 0));
            if (ImGui::BeginDragDropSource()) {
                ImGui::SetDragDropPayload(inv ? "ZGW_INV_ORDER" : "ZGW_EXP_ORDER", &j, sizeof j);
                ImGui::TextUnformatted(zgw_pose_catalog_id(i));
                ImGui::EndDragDropSource();
            }
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload *p = ImGui::AcceptDragDropPayload(inv ? "ZGW_INV_ORDER" : "ZGW_EXP_ORDER"))
                    if (p->DataSize == sizeof(int)) { memcpy(&from, p->Data, sizeof from); to = j; }
                ImGui::EndDragDropTarget();
            }
            ImGui::EndDisabled();
            ImGui::TableSetColumnIndex(1); align(side); pose_icon(tex, i, side);
            ImGui::TableSetColumnIndex(2); align(ImGui::GetFrameHeight());
            ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(zgw_pose_catalog_id(i));
            ImGui::TableSetColumnIndex(3); align(2 * ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y);
            ImGui::BeginDisabled(locked || j == 0);
            if (ImGui::Button(menu_text(UI_MENU_ZGW_FAVORITES_MOVE_UP), ImVec2(-1, 0))) { from = j; to = j - 1; }
            ImGui::EndDisabled();
            ImGui::BeginDisabled(locked || j == n - 1);
            if (ImGui::Button(menu_text(UI_MENU_ZGW_FAVORITES_MOVE_DOWN), ImVec2(-1, 0))) { from = j; to = j + 1; }
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (from >= 0 && to >= 0) { zgw_pose_move(inv, from, to); opt_save_soon(); }
}

using namespace pose_favorites_io;
static UiTextId io_result = (UiTextId)0;
static std::string favorites_path() {
    char exe[PLAT_PATH_MAX];
    if (!plat_exe_path(exe, sizeof exe)) return {};
    char *cut = plat_last_sep(exe);
    if (!cut) return {};
    cut[1] = 0;
    return std::string(exe) + "pose_favorites.ini";
}
static std::vector<std::string_view> catalog_ids() {
    std::vector<std::string_view> ids;
    for (int i = 0, n = zgw_pose_catalog_count(); i < n; ++i) ids.emplace_back(zgw_pose_catalog_id(i));
    return ids;
}
static void export_favorites() {
    const std::string path = favorites_path();
    Values values;
    for (int inv = 0; inv < 2; ++inv) {
        uint8_t order[ZGW_POSES_MAX];
        const int n = zgw_pose_ordered(inv, 1, order);
        // Store the effective ordered selections, not stale or repeated IDs from an earlier catalog.
        for (int j = 0; j < n; ++j) {
            if (j) values[2 * inv] += '|';
            values[2 * inv] += zgw_pose_catalog_id(order[j]);
        }
        values[2 * inv + 1] = values[2 * inv];
    }
    values[4] = !values[2].empty() && cfg_bool(keys[4]) ? "1" : "0";
    values[5] = !values[2].empty() && cfg_bool(keys[5]) ? "1" : "0";
    const std::string text = serialize(values);
    const bool ok = !path.empty() && plat_file_write_atomic(path.c_str(), text.data(), text.size());
    io_result = ok ? UI_MENU_ZGW_FAVORITES_EXPORTED : UI_MENU_ZGW_FAVORITES_EXPORT_FAILED;
}
static void import_favorites() {
    const std::string path = favorites_path();
    if (path.empty() || !plat_file_exists(path.c_str())) { io_result = UI_MENU_ZGW_FAVORITES_IMPORT_MISSING; return; }
    const int64_t size = plat_file_size(path.c_str());
    if (size < 0 || size > (int64_t)max_file) { io_result = UI_MENU_ZGW_FAVORITES_IMPORT_INVALID; return; }
    uint64_t n = 0;
    uint8_t *data = plat_file_read(path.c_str(), &n);
    if (!data) { io_result = UI_MENU_ZGW_FAVORITES_IMPORT_INVALID; return; }
    Values values;
    std::string bad_pose;
    const Result result = parse(std::string_view((const char *)data, (size_t)n), catalog_ids(), values, &bad_pose);
    free(data);
    if (result != Result::Ok) {
        if (result == Result::UnknownPose)
            rt_log("zgw poses: import rejected unknown pose id '%s'", bad_pose.c_str());
        io_result = result == Result::UnknownPose ? UI_MENU_ZGW_FAVORITES_IMPORT_UNKNOWN : UI_MENU_ZGW_FAVORITES_IMPORT_INVALID;
        return;
    }
    for (const auto key : keys) if (cfg_from_env(key)) { io_result = UI_MENU_ZGW_FAVORITES_IMPORT_LOCKED; return; }
    if (values[2].empty()) values[4] = values[5] = "0";
    for (size_t i = 0; i < keys.size(); ++i) cfg_set(keys[i], values[i].c_str());
    opt_save_soon();
    io_result = UI_MENU_ZGW_FAVORITES_IMPORTED;
}
}
static void request_pose_drawer() { drawer_open = drawer_request = true; }
bool pose_favorites_drawer_open(void) { return drawer_open || drawer_close_frame == ImGui::GetFrameCount(); }

void pose_favorites_drawer(float anchor, float scale) {
    if (!drawer_open) return;
    static float saved_anchor;
    if (drawer_request) { saved_anchor = anchor; ImGui::OpenPopup("##zgw_favorites_drawer"); drawer_request = false; io_result = (UiTextId)0; }
    const float s = 1.5f * scale, margin = 8 * s;
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    const float width = std::min(disp.x - 2 * margin, std::max(480 * s, disp.x - saved_anchor - 2 * margin));
    const float top = std::min(64 * s, disp.y * .14f), height = std::max(1.f, disp.y - top - 52 * s);
    ImGui::SetNextWindowPos(ImVec2(disp.x - width - margin, top), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(width, height), ImGuiCond_Always);
    if (ImGui::BeginPopup("##zgw_favorites_drawer", ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(menu_text(UI_MENU_ZGW_FAVORITES_MANAGE));
        ImGui::SameLine();
        const float close_w = ImGui::CalcTextSize(menu_text(UI_MENU_ZGW_FAVORITES_CLOSE)).x + 2 * ImGui::GetStyle().FramePadding.x;
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.f, ImGui::GetContentRegionAvail().x - close_w));
        if (ImGui::Button(menu_text(UI_MENU_ZGW_FAVORITES_CLOSE))) drawer_open = false;
        const UiTextId tabs[3] = {UI_MENU_ZGW_FAVORITES_BROWSE, UI_MENU_ZGW_EXPLORATION_ORDER, UI_MENU_ZGW_INVENTORY_ORDER};
        if (ImGui::BeginTable("##pose_tabs", 3, ImGuiTableFlags_SizingStretchSame)) {
            ImGui::TableNextRow();
            ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(.5f, .5f));
            for (int i = 0; i < 3; i++) {
                ImGui::TableSetColumnIndex(i);
                if (ImGui::Selectable(menu_text(tabs[i]), drawer_tab == i, ImGuiSelectableFlags_NoAutoClosePopups,
                                      ImVec2(0, ImGui::GetFrameHeight()))) drawer_tab = i;
            }
            ImGui::PopStyleVar();
            ImGui::EndTable();
        }
        inventory_option(keys[4], UI_MENU_ZGW_INVENTORY_NO_VANILLA, UI_MENU_ZGW_FAVORITES_NO_VANILLA_DESC);
        inventory_option(keys[5], UI_MENU_ZGW_INVENTORY_NO_NEUTRAL, UI_MENU_ZGW_FAVORITES_NO_NEUTRAL_DESC);
        uint8_t pick[ZGW_POSES_MAX];
        if (ImGui::BeginTable("##pose_counts", 2, ImGuiTableFlags_SizingStretchSame)) {
            ImGui::TableNextRow();
            for (int inv = 0; inv < 2; inv++) {
                ImGui::TableSetColumnIndex(inv);
                ImGui::PushID(inv);
                const int n = zgw_pose_ordered(inv, 1, pick);
                ImGui::AlignTextToFramePadding();
                ImGui::Text("%s: %d", menu_text(inv ? UI_MENU_ZGW_FAVORITES_INVENTORY : UI_MENU_ZGW_FAVORITES_EXPLORATION), n);
                ImGui::SameLine();
                ImGui::BeginDisabled(!n || cfg_from_env(member_key(inv)));
                if (ImGui::Button(menu_text(UI_MENU_ZGW_FAVORITES_CLEAR))) { zgw_pose_clear(inv); opt_save_soon(); }
                ImGui::EndDisabled();
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        const int count = zgw_pose_catalog_count();
        ImGui::BeginDisabled(count <= 0);
        if (ImGui::Button(menu_text(UI_MENU_ZGW_FAVORITES_EXPORT))) export_favorites();
        ImGui::SameLine();
        if (ImGui::Button(menu_text(UI_MENU_ZGW_FAVORITES_IMPORT))) import_favorites();
        ImGui::EndDisabled();
        if (io_result) ImGui::TextWrapped("%s", menu_text(io_result));
        ImGui::Separator();
        ensure_pose_icons(count);
        const MenuTarget *t = menu_target();
        VkDescriptorSet tex = t && icons.count ? menu_texture(MENU_TEX_ZGW_POSES, t, icons.rgba.data(),
                        IconCols * IconSide, icons.height, icons.changed) : VK_NULL_HANDLE;
        if (t && icons.count) icons.changed = false;
        if (count) {
            ImGui::Text(menu_text(UI_MENU_ZGW_FAVORITES_TOTAL), count);
            ImGui::PushID(drawer_tab);
            if (ImGui::BeginChild("##pose_body", ImVec2(0, 0))) {
                if (!drawer_tab) browse_poses(tex, count, s);
                else order_poses(tex, drawer_tab == 2, s);
            }
            ImGui::EndChild();
            ImGui::PopID();
        } else ImGui::TextWrapped("%s", menu_text(UI_MENU_ZGW_FAVORITES_NO_POSES));
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) drawer_open = false;
        if (!drawer_open) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    } else drawer_open = false;
    if (!drawer_open) drawer_close_frame = ImGui::GetFrameCount();
}
