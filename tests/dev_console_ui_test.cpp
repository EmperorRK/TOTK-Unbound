// The console's window without the game: what is typed reaches the command line, also when it opens for the second time.
//   clang++ -std=c++20 -I runtime -I runtime/third_party/imgui -I <Vulkan headers> tests/dev_console_ui_test.cpp runtime/ui/dev_console_ui.cpp
//       runtime/third_party/imgui/imgui{,_draw,_tables,_widgets}.cpp -o dev_console_ui_test && ./dev_console_ui_test
#include <cstdio>
#include <cstring>
#include <string>
#include "imgui.h"
#include "dev_console.h"
#include "ui/dev_console_ui.h"

static int typing;   // 1: opened, 2: it takes the keys
static std::string ran, before = "older";
extern "C" {
int menu_is_open(void) { return 0; }
int dev_console_typing(void) { return typing; }
void dev_console_ready(void) { if (typing) typing = 2; }
void dev_console_close(void) { typing = 0; }
int dev_console_lines(void) { return 0; }
const ConsoleLine *dev_console_line(int) { return nullptr; }
int dev_console_run(const char *line) { return ran = line, 1; }
const char *dev_console_before(int back) { return back == 1 ? before.c_str() : nullptr; }
int dev_console_complete(const char *, char *, int) { return 0; }
}

// As menu.cpp: no frame at all while nothing is on screen.
static void frames(int n) {
    for (int i = 0; i < n && typing; i++) {
        ImGui::NewFrame();
        dev_console_draw(1280, 720, 1);
        ImGui::Render();
    }
}
static void key(ImGuiKey k) {
    ImGui::GetIO().AddKeyEvent(k, true), frames(3);
    ImGui::GetIO().AddKeyEvent(k, false), frames(3);
}
static void type(const char *text) {
    for (; *text; text++) if (typing == 2) ImGui::GetIO().AddInputCharacter((unsigned)*text), frames(1);
    key(ImGuiKey_Enter);
}
static int wrong;
static void check(const char *what, const char *wanted) {
    if (ran != wanted) printf("%s: \"%s\" ran, not \"%s\"\n", what, ran.c_str(), wanted), wrong++;
    ran.clear();
}

int main() {
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr, io.DisplaySize = ImVec2(1280, 720), io.DeltaTime = 1 / 60.f;
    unsigned char *pixels;
    int w, h;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
    typing = 1, frames(5);
    type("help"), check("the first line", "help");
    type("pos"), check("the next line", "pos");
    key(ImGuiKey_UpArrow);
    typing = 0;   // closed by its key, with a line left in it
    typing = 1, frames(5);
    type("bench start"), check("opened again after a line was left", "bench start");
    typing = 0, typing = 1, frames(5);
    type("pos"), check("opened again after an empty line", "pos");
    key(ImGuiKey_Escape);
    if (typing) printf("Esc leaves it open\n"), wrong++;
    typing = 1, frames(5);
    type("pos"), check("opened again after Esc", "pos");
    printf("developer console window: %s\n", wrong ? "wrong" : "fine");
    return wrong != 0;
}
