// Quake-style drop-down developer console overlay (toggled with ` when -dev or TOTK_DEV_CONSOLE=1).
#include "dev_console_ui.h"

#include <cstdio>
#include <cstring>

#include "imgui.h"
#include "../dev_console.h"

static char g_input[DEV_CON_LINE_CAP];
static int  g_hist_pos = -1;
static bool g_focus_input = false;
static bool g_scroll_bottom = false;

static int input_callback(ImGuiInputTextCallbackData *data) {
    if (data->EventFlag == ImGuiInputTextFlags_CallbackCompletion) {
        char match[DEV_CON_LINE_CAP];
        if (dev_console_complete(data->Buf, match, sizeof match)) {
            data->DeleteChars(0, data->BufTextLen);
            data->InsertChars(0, match);
            data->InsertChars(data->BufTextLen, " ");
        }
    } else if (data->EventFlag == ImGuiInputTextFlags_CallbackHistory) {
        int count = dev_console_history_count();
        if (count <= 0) return 0;
        if (data->EventKey == ImGuiKey_UpArrow) {
            if (g_hist_pos < 0) g_hist_pos = count - 1;
            else if (g_hist_pos > 0) g_hist_pos--;
        } else if (data->EventKey == ImGuiKey_DownArrow) {
            if (g_hist_pos >= 0 && g_hist_pos + 1 < count) g_hist_pos++;
            else g_hist_pos = -1;
        }
        const char *entry = g_hist_pos >= 0 ? dev_console_history_get(g_hist_pos) : "";
        data->DeleteChars(0, data->BufTextLen);
        if (entry) data->InsertChars(0, entry);
    }
    return 0;
}

void dev_console_ui_draw(unsigned width, unsigned height, float scale) {
    if (!dev_console_enabled()) return;

    if (ImGui::IsKeyPressed(ImGuiKey_GraveAccent, false)) {
        dev_console_toggle();
        if (dev_console_is_open()) {
            g_focus_input = true;
            g_hist_pos = -1;
        }
    }
    if (!dev_console_is_open()) return;

    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        dev_console_set_open(0);
        return;
    }

    const float panel_h = (float)height * 0.42f;
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2((float)width, panel_h), ImGuiCond_Always);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.06f, 0.07f, 0.10f, 0.90f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f * scale, 10.0f * scale));

    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                   ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                                   ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::Begin("##dev_console", nullptr, flags)) {
        ImGui::TextColored(ImVec4(0.45f, 0.78f, 1.0f, 1.0f), "TOTK: Unbound Developer Console (` or Esc to close, Tab to complete)");
        ImGui::Separator();

        const float footer_h = ImGui::GetFrameHeightWithSpacing() + 4.0f * scale;
        if (ImGui::BeginChild("##dev_console_scroll", ImVec2(0.0f, -footer_h), false, ImGuiWindowFlags_HorizontalScrollbar)) {
            int n = dev_console_line_count();
            DevConsoleLine line;
            for (int i = 0; i < n; i++) {
                if (!dev_console_line_get(i, &line)) continue;
                ImVec4 col(0.88f, 0.90f, 0.94f, 1.0f);
                if (line.level == DEV_CON_OK)   col = ImVec4(0.45f, 0.92f, 0.55f, 1.0f);
                if (line.level == DEV_CON_WARN) col = ImVec4(0.98f, 0.80f, 0.35f, 1.0f);
                if (line.level == DEV_CON_ERR)  col = ImVec4(1.00f, 0.45f, 0.45f, 1.0f);
                ImGui::TextColored(col, "%s", line.text);
            }
            if (g_scroll_bottom) {
                ImGui::SetScrollHereY(1.0f);
                g_scroll_bottom = false;
            }
        }
        ImGui::EndChild();

        ImGui::Separator();
        ImGui::SetNextItemWidth(-1.0f);
        if (g_focus_input) {
            ImGui::SetKeyboardFocusHere();
            g_focus_input = false;
        }
        const ImGuiInputTextFlags in_flags = ImGuiInputTextFlags_EnterReturnsTrue |
                                             ImGuiInputTextFlags_CallbackCompletion |
                                             ImGuiInputTextFlags_CallbackHistory;
        if (ImGui::InputText("##dev_console_in", g_input, sizeof g_input, in_flags, input_callback)) {
            if (g_input[0]) {
                dev_console_exec(g_input);
                g_input[0] = 0;
                g_hist_pos = -1;
                g_scroll_bottom = true;
            }
            g_focus_input = true;
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
}
