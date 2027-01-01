// The developer console over the game: what it said and a line to type in (dev_console.c has the commands). menu.cpp feeds
// Dear ImGui the keyboard while dev_console_typing.
#include "ui/dev_console_ui.h"

#include <cstdio>

#include "imgui.h"
#include "dev_console.h"
#include "ui/menu.h"

static int back;   // how many commands ago the one in the line was typed; 0: it is a new one

static int while_typing(ImGuiInputTextCallbackData *data) {
    if (data->EventFlag == ImGuiInputTextFlags_CallbackCompletion) {
        char whole[CONSOLE_LINE];
        if (!dev_console_complete(data->Buf, whole, sizeof whole)) return 0;
        data->DeleteChars(0, data->BufTextLen);
        data->InsertChars(0, whole);
        return 0;
    }
    const int wanted = back + (data->EventKey == ImGuiKey_UpArrow ? 1 : -1);
    const char *line = wanted > 0 ? dev_console_before(wanted) : "";
    if (wanted < 0 || !line) return 0;
    back = wanted;
    data->DeleteChars(0, data->BufTextLen);
    data->InsertChars(0, line);
    return 0;
}

void dev_console_draw(float width, float height, float scale) {
    static char text[CONSOLE_LINE];
    if (menu_is_open()) dev_console_close();   // F1 works over it: the keyboard is the menu's then
    const int state = dev_console_typing();
    if (!state) return;
    const bool open = state > 1;   // not in the first frame, before dev_console_ready
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(width, height * .42f));
    ImGui::SetNextWindowBgAlpha(.92f);
    if (!open) ImGui::SetNextWindowFocus();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16 * scale, 10 * scale));
    if (ImGui::Begin("##dev_console", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove |
                                                   ImGuiWindowFlags_NoNav)) {
        ImGui::SetWindowFontScale(.7f);
        // There may be no frame at all while the console is closed, and then Dear ImGui still holds the line as it was: a name
        // of its own for each opening starts an empty one.
        static int opening, seen;
        if (!open) text[0] = 0, back = 0, opening++;
        if (ImGui::BeginChild("##said", ImVec2(0, -ImGui::GetFrameHeightWithSpacing()))) {
            if (!dev_console_lines()) ImGui::TextDisabled("help lists the commands. Tab completes one, Up brings back the last.");
            for (int i = 0; i < dev_console_lines(); i++) {
                const ConsoleLine *l = dev_console_line(i);
                const ImVec4 ink = l->kind == CONSOLE_WRONG ? ImVec4(1, .55f, .5f, 1) : l->kind == CONSOLE_DONE ? ImVec4(.6f, .9f, .65f, 1)
                                                                                      : ImGui::GetStyleColorVec4(ImGuiCol_Text);
                ImGui::PushStyleColor(ImGuiCol_Text, ink);
                ImGui::TextUnformatted(l->text);
                ImGui::PopStyleColor();
            }
            if (!open || seen) ImGui::SetScrollHereY(1), seen = 0;
        }
        ImGui::EndChild();
        if (!open || !ImGui::IsAnyItemActive()) ImGui::SetKeyboardFocusHere();
        ImGui::PushID(opening);
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::InputText("##line", text, sizeof text, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackCompletion |
                                                              ImGuiInputTextFlags_CallbackHistory, while_typing)) {
            dev_console_run(text);
            text[0] = 0, back = 0, seen = 1;
        }
        ImGui::PopID();
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) dev_console_close();
        else dev_console_ready();
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
}
