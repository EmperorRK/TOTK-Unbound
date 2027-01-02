// The Advanced page: how the work is spread over the PC, fixes that can be switched off to look for a fault, what helps
// with a report, and the reset of every setting. Included by menu.cpp.
//
// Most of these rows are a setting and its words and nothing else, so they stand in one table (kAdvanced) that
// tab_advanced walks. A row that has to ask the PC something first is a function, and the table names it in its place.
// The groups and the order the player sees are menu_dock.inc's; the search takes the group names from here.
// tools/menu_map.py reads the adv_ entries the way it reads opt_ calls elsewhere: key and label stay written out.

struct AdvancedRow {
    enum Kind { GROUP, SWITCH, PICK, NUMBER, THREADS, FREE_TEXT, OWN } kind;
    const char *key;
    UiTextId label, desc;
    UiTextId names[4];          // PICK: the names of the values, in cfg_meta's order
    int count;
    float lo, hi, step;         // NUMBER
    const char *text;           // NUMBER: how it is written. FREE_TEXT: what On stores
    void (*draw)(void);         // OWN
};

static constexpr AdvancedRow adv_group(UiTextId title) { return {AdvancedRow::GROUP, nullptr, title, title, {}, 0, 0, 0, 0, nullptr, nullptr}; }
static constexpr AdvancedRow adv_own(void (*draw)(void)) {
    return {AdvancedRow::OWN, nullptr, UiTextId{}, UiTextId{}, {}, 0, 0, 0, 0, nullptr, draw};
}
static constexpr AdvancedRow adv_toggle(const char *key, UiTextId label, UiTextId desc) {
    return {AdvancedRow::SWITCH, key, label, desc, {}, 0, 0, 0, 0, nullptr, nullptr};
}
template <class... Names>
static constexpr AdvancedRow adv_choice(const char *key, UiTextId label, UiTextId desc, Names... names) {
    return {AdvancedRow::PICK, key, label, desc, {names...}, (int)sizeof...(names), 0, 0, 0, nullptr, nullptr};
}
// Not set, the port decides; 0 and 1 overrule it.
static constexpr AdvancedRow adv_auto(const char *key, UiTextId label, UiTextId desc) {
    return adv_choice(key, label, desc, UI_MENU_AUTO, UI_MENU_OFF, UI_MENU_ON);
}
static constexpr AdvancedRow adv_slider(const char *key, UiTextId label, UiTextId desc, float lo, float hi, float step, const char *written) {
    return {AdvancedRow::NUMBER, key, label, desc, {}, 0, lo, hi, step, written, nullptr};
}
// How many threads a job gets; not set, the port goes by the number of cores.
static constexpr AdvancedRow adv_threads(const char *key, UiTextId label, UiTextId desc) {
    return {AdvancedRow::THREADS, key, label, desc, {}, 0, 0, 0, 0, nullptr, nullptr};
}
// A setting that takes any text, as a switch: On stores on_value, and any other text in totk.ini counts as On too.
static constexpr AdvancedRow adv_text(const char *key, UiTextId label, UiTextId desc, const char *on_value) {
    return {AdvancedRow::FREE_TEXT, key, label, desc, {}, 0, 0, 0, 0, on_value, nullptr};
}

static void adv_draw(const AdvancedRow &r) {
    switch (r.kind) {
    case AdvancedRow::GROUP: opt_group(r.label); return;
    case AdvancedRow::OWN: r.draw(); return;
    case AdvancedRow::SWITCH: opt_toggle(r.key, r.label, r.desc); return;
    case AdvancedRow::PICK: opt_choice(r.key, r.label, r.names, r.count, r.desc); return;
    case AdvancedRow::NUMBER: opt_slider(r.key, r.label, r.lo, r.hi, r.desc, r.step, r.text); return;
    case AdvancedRow::THREADS:
    case AdvancedRow::FREE_TEXT: break;
    }
    const bool threads = r.kind == AdvancedRow::THREADS;
    Choices list;
    list.add("", menu_text(threads ? UI_MENU_AUTO : UI_MENU_OFF));
    if (threads) list.add({"1", "2", "4", "6", "8", "12", "16", "24", "32", "48", "64"});
    else list.add(r.text, menu_text(UI_MENU_ON));
    opt_choice_list(r.key, r.label, list.values(), list.names(), list.count(), r.desc, threads ? -1 : *cfg_value(r.key) != 0);
}

// ---- the rows with something to find out first

// The threads that record the game's drawing side by side. They are made at the start, so the note says how many work
// now, which is not what a changed row says.
static void row_replay_workers(void) {
    Choices list;
    list.add("0", menu_text(UI_MENU_OFF));
    list.add({"2", "3", "4", "6", "8", "12", "16"});
    char note[64] = "";
    if (const int now = vk_exec_replay_workers(); now >= 0)
        snprintf(note, sizeof note, menu_text(UI_MENU_REPLAY_WORKERS_NOW),
                 now ? std::to_string(now).c_str() : menu_text(UI_MENU_OFF));
    opt_choice_list("TOTK_REPLAY_WORKERS", UI_MENU_REPLAY_WORKERS, list.values(), list.names(), list.count(),
                    UI_MENU_REPLAY_WORKERS_DESC, -1, *note ? note : nullptr);
}

// Khronos' checking layer comes with the Vulkan SDK. Without it the switch would do nothing, so it is greyed out and says
// why; one that is on already can still be switched off. The layers are looked up once: they do not change while we run.
static void row_vk_validation(void) {
    static const bool installed = [] {
        std::vector<VkLayerProperties> layers;
        for (VkResult got = VK_INCOMPLETE; got == VK_INCOMPLETE;) {   // INCOMPLETE: one was installed between the two calls
            uint32_t count = 0;
            if (vkEnumerateInstanceLayerProperties(&count, nullptr) != VK_SUCCESS) return false;
            layers.resize(count);
            got = vkEnumerateInstanceLayerProperties(&count, layers.data());
            if (got < 0) return false;
            layers.resize(count);
        }
        for (const VkLayerProperties &layer : layers)
            if (!strcmp(layer.layerName, "VK_LAYER_KHRONOS_validation")) return true;
        return false;
    }();
    if (!installed && !cfg_bool("TOTK_VK_VALIDATION")) opt_disable_next(UI_MENU_VK_VALIDATION_MISSING);
    opt_toggle("TOTK_VK_VALIDATION", UI_MENU_VK_VALIDATION, UI_MENU_VK_VALIDATION_DESC);
}

static void row_input_record(void) {   // the recording goes beside the log
    const std::string dir = log_folder(), file = (dir.empty() ? "." : dir) + "/input-record.txt";
    adv_draw(adv_text("TOTK_INPUT_RECORD", UI_MENU_INPUT_RECORD, UI_MENU_INPUT_RECORD_DESC, file.c_str()));
}

static void row_open_log(void) {
    static ActionNote note;
    folder_button("##open_log", UI_MENU_OPEN_LOG, UI_MENU_OPEN_LOG_DESC, note, log_folder);
}

static void row_open_reports(void) {
    static ActionNote note;
    folder_button("##open_reports", UI_MENU_OPEN_REPORTS, UI_MENU_OPEN_REPORTS_DESC, note, [] {
        char dir[PLAT_PATH_MAX];
        problem_report_folder(dir, sizeof dir);
        plat_file_mkdir_p(dir);   // before the first report there is none
        return std::string(dir);
    });
}

static void row_problem_report(void) {
    const UiTextId value = problem_report_busy() ? UI_MENU_PROBLEM_REPORT_SAVING : UI_MENU_PROBLEM_REPORT_SAVE;
    if (opt_text_row("##problem_report", menu_text(UI_MENU_PROBLEM_REPORT), menu_text(value), "Ctrl+F8",
                     menu_text(UI_MENU_PROBLEM_REPORT_DESC), false) == 2)
        menu_problem_report();
}

static void row_copy_info(void) {
    static ActionNote note;
    if (!opt_button("##copy_info", UI_MENU_COPY_INFO, UI_MENU_COPY_INFO_DESC, action_value(note, UI_MENU_COPY_INFO_DONE))) return;
    std::vector<char> text(16384);
    action_done(note, sysinfo_text(text.data(), text.size()) > 0 && plat_clipboard_set(text.data()));
}

// ---- the reset

// Every setting the menu can show goes back to its default, in totk.ini too; what the environment sets stays.
// Plain C on purpose: tests/settings_menu_test.py compiles this body with the settings.
static void reset_all(void) {
    int count = 0, rows = 0;
    while (cfg_meta_at(rows)) rows++;
    const char **keys = (const char **)malloc(sizeof *keys * (size_t)(rows + 1));
    if (!keys) return;
    for (int i = 0; i < rows; i++) {
        keys[count] = cfg_meta_at(i)->key;
        // Left alone: Dream Home sizes the house save arrays at start, and turning it off with more rooms than the game's
        // own limit costs the rooms past it (its description says so). Its own row still turns it off.
        count += strcmp(keys[count], "DREAM_HOME") != 0;
    }
    count = cfg_reset(keys, count) + binds_clear();
    free(keys);
    opt_save_soon();
    rt_log("menu: reset %d settings to their defaults", count);
}

// The question before it, over the menu. The cursor starts on No.
static void reset_confirm(void) {
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal("##reset_confirm", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::TextUnformatted(menu_text(UI_MENU_RESET_CONFIRM));
    ImGui::Spacing();
    const char *const no = menu_text(UI_MENU_RESET_NO), *const yes = menu_text(UI_MENU_RESET_YES);
    const ImVec2 size(std::max(ImGui::CalcTextSize(no).x, ImGui::CalcTextSize(yes).x) + 4 * ImGui::GetStyle().FramePadding.x, 0);
    bool done = ImGui::Button(no, size);
    if (ImGui::IsWindowAppearing()) ImGui::SetItemDefaultFocus();
    ImGui::SameLine();
    if (ImGui::Button(yes, size)) {
        reset_all();
        done = true;
    }
    done |= ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
    if (done) {
        ImGui::CloseCurrentPopup();
        opt_focus_key("##reset");   // back on the row it came from
    }
    ImGui::EndPopup();
}

// ---- the page

static const AdvancedRow kAdvanced[] = {
    adv_group(UI_MENU_GROUP_REPORT),
    adv_toggle("TOTK_PROBLEM_REC", UI_MENU_PROBLEM_REC, UI_MENU_PROBLEM_REC_DESC),
    adv_own(row_problem_report),
    adv_own(row_open_reports),

    adv_group(UI_MENU_GROUP_SCHED),
    adv_choice("TOTK_ASYNC_PREEMPT", UI_MENU_ASYNC_PREEMPT, UI_MENU_ASYNC_PREEMPT_DESC,
               UI_MENU_PREEMPT_OFF, UI_MENU_PREEMPT_ON, UI_MENU_PREEMPT_INHERIT),
    adv_toggle("TOTK_HOST_CHECKPOINT", UI_MENU_HOST_CHECKPOINT, UI_MENU_HOST_CHECKPOINT_DESC),
    adv_toggle("TOTK_SYNC_AHEAD", UI_MENU_SYNC_AHEAD, UI_MENU_SYNC_AHEAD_DESC),
    adv_toggle("TOTK_REPLAY_ASYNC", UI_MENU_REPLAY_ASYNC, UI_MENU_REPLAY_ASYNC_DESC),
    adv_own(row_replay_workers),
    adv_toggle("TOTK_TIMER_1MS", UI_MENU_TIMER_1MS, UI_MENU_TIMER_1MS_DESC),

    adv_group(UI_MENU_GROUP_SHADERS),
    adv_choice("TOTK_PIPE_WAIT", UI_MENU_PIPE_WAIT, UI_MENU_PIPE_WAIT_DESC, UI_MENU_PIPE_WAIT_DEFAULT, UI_MENU_PIPE_WAIT_DRAW),
    adv_choice("TOTK_PIPE_SKIP", UI_MENU_PIPE_SKIP, UI_MENU_PIPE_SKIP_DESC,
               UI_MENU_PIPE_SKIP_STRICT, UI_MENU_PIPE_SKIP_ANY, UI_MENU_PIPE_SKIP_FULLSCREEN),
    adv_toggle("TOTK_LIB_PREBUILD", UI_MENU_LIB_PREBUILD, UI_MENU_LIB_PREBUILD_DESC),
    adv_threads("TOTK_LIB_PREBUILD_THREADS", UI_MENU_LIB_PREBUILD_THREADS, UI_MENU_LIB_PREBUILD_THREADS_DESC),
    adv_toggle("TOTK_PIPE_PREBUILD", UI_MENU_PIPE_PREBUILD, UI_MENU_PIPE_PREBUILD_DESC),
    adv_threads("TOTK_PREWARM_XLATE", UI_MENU_PREWARM_XLATE, UI_MENU_PREWARM_XLATE_DESC),
    adv_toggle("TOTK_GPL", UI_MENU_GPL, UI_MENU_GPL_DESC),

    adv_group(UI_MENU_GROUP_TEXMEM),
    adv_choice("TOTK_ASTC", UI_MENU_ASTC, UI_MENU_ASTC_DESC,
               UI_MENU_ASTC_AUTO, UI_MENU_ASTC_GPU, UI_MENU_ASTC_NATIVE, UI_MENU_ASTC_CPU),
    adv_choice("TOTK_MEMORY", UI_MENU_MEMORY, UI_MENU_MEMORY_DESC,
               UI_MENU_MEMORY_AUTO, UI_MENU_MEMORY_IMPORT, UI_MENU_MEMORY_MIRROR, UI_MENU_MEMORY_VERIFY),
    adv_toggle("TOTK_TEX_ALIAS", UI_MENU_TEX_ALIAS, UI_MENU_TEX_ALIAS_DESC),
    adv_slider("TOTK_TEX_VRAM_PRESSURE", UI_MENU_TEX_VRAM_PRESSURE, UI_MENU_TEX_VRAM_PRESSURE_DESC, 0, 100, 1, "%.0f%%"),

    adv_group(UI_MENU_GROUP_FIXES),
    adv_toggle("TOTK_LOD_GUARD", UI_MENU_LOD_GUARD, UI_MENU_LOD_GUARD_DESC),
    adv_toggle("TOTK_FIX_C0", UI_MENU_FIX_C0, UI_MENU_FIX_C0_DESC),
    adv_toggle("TOTK_FIX_ZERO", UI_MENU_FIX_ZERO, UI_MENU_FIX_ZERO_DESC),
    adv_toggle("TOTK_SHADER_MEMO", UI_MENU_SHADER_MEMO, UI_MENU_SHADER_MEMO_DESC),
    adv_toggle("TOTK_TEX_MEMO", UI_MENU_TEX_MEMO, UI_MENU_TEX_MEMO_DESC),
    adv_toggle("TOTK_DESC_TEMPLATE", UI_MENU_DESC_TEMPLATE, UI_MENU_DESC_TEMPLATE_DESC),
    adv_slider("TOTK_SPLIT_DRAWS", UI_MENU_SPLIT_DRAWS, UI_MENU_SPLIT_DRAWS_DESC, 0, 1000, 8, "%.0f"),

    adv_group(UI_MENU_GROUP_VULKAN),
    adv_own(row_vk_validation),
    adv_auto("TOTK_VK_DYN_VERTEX", UI_MENU_VK_DYN_VERTEX, UI_MENU_VK_DYN_VERTEX_DESC),
    adv_auto("TOTK_VK_DYN_A2C", UI_MENU_VK_DYN_A2C, UI_MENU_VK_DYN_A2C_DESC),
    adv_toggle("TOTK_VK_SUBGROUP_PIN", UI_MENU_VK_SUBGROUP_PIN, UI_MENU_VK_SUBGROUP_PIN_DESC),

    adv_group(UI_MENU_GROUP_DIAG),
    adv_text("TOTK_TRACE", UI_MENU_TRACE, UI_MENU_TRACE_DESC, "perf"),
    adv_toggle("TOTK_FLIGHT", UI_MENU_FLIGHT, UI_MENU_FLIGHT_DESC),
    adv_slider("TOTK_FLIGHT_SPIKE_MS", UI_MENU_FLIGHT_SPIKE_MS, UI_MENU_FLIGHT_SPIKE_MS_DESC, 20, 1000, 10, "%.0f"),
    adv_auto("TOTK_PASS_CRUMBS", UI_MENU_PASS_CRUMBS, UI_MENU_PASS_CRUMBS_DESC),
    adv_own(row_input_record),
    adv_own(row_open_log),
    adv_own(row_copy_info),
};

static void tab_advanced(float scale) {
    opt_begin("##advanced", scale);
    for (const AdvancedRow &row : kAdvanced) adv_draw(row);
    const bool reset = opt_button("##reset", UI_MENU_RESET, UI_MENU_RESET_DESC);
    opt_end();
    if (reset) ask_popup("##reset_confirm");
}
