// Inventory+ button prompt resolution across Switch, Xbox, PlayStation, and PC (with default and remapped keys).
#include "ui/pouch_prompts.h"

#include <cassert>
#include <cstring>

extern "C" {
void rt_log(const char *fmt, ...) { (void)fmt; }
const char *cfg_get(const char *name) { (void)name; return nullptr; }
double cfg_double(const char *name) { (void)name; return 0.0; }
}

static bool eq(const pouch_prompts::Prompt &p, const char *label, bool pc_key = false) {
    return p.shape == pouch_prompts::SHAPE_TEXT && !std::strcmp(p.label, label) && p.pc_key == pc_key;
}

int main() {
    using namespace pouch_prompts;
    input_map_reset();
    InputMap map = input_map;

    // Switch prompts preserve Switch names unchanged.
    assert(eq(resolve("A", PROMPTS_NINTENDO, PAD_LAYOUT_NINTENDO, &map), "A"));
    assert(eq(resolve("ZL", PROMPTS_NINTENDO, PAD_LAYOUT_XBOX, &map), "ZL"));
    assert(eq(resolve("L3", PROMPTS_NINTENDO, PAD_LAYOUT_WESTERN, &map), "L3"));
    assert(eq(resolve("Ctrl+F", PROMPTS_NINTENDO, PAD_LAYOUT_NINTENDO, &map), "Ctrl+F"));

    // Xbox prompts adapt shoulders/triggers and face-button swaps by pad layout.
    assert(eq(resolve("L", PROMPTS_XBOX, PAD_LAYOUT_XBOX, &map), "LB"));
    assert(eq(resolve("R", PROMPTS_XBOX, PAD_LAYOUT_XBOX, &map), "RB"));
    assert(eq(resolve("ZL", PROMPTS_XBOX, PAD_LAYOUT_XBOX, &map), "LT"));
    assert(eq(resolve("ZR", PROMPTS_XBOX, PAD_LAYOUT_XBOX, &map), "RT"));
    assert(eq(resolve("+", PROMPTS_XBOX, PAD_LAYOUT_XBOX, &map), "Menu"));
    assert(eq(resolve("-", PROMPTS_XBOX, PAD_LAYOUT_XBOX, &map), "View"));
    assert(eq(resolve("A", PROMPTS_XBOX, PAD_LAYOUT_XBOX, &map), "A"));
    assert(eq(resolve("B", PROMPTS_XBOX, PAD_LAYOUT_XBOX, &map), "B"));
    assert(eq(resolve("X", PROMPTS_XBOX, PAD_LAYOUT_XBOX, &map), "X"));
    assert(eq(resolve("Y", PROMPTS_XBOX, PAD_LAYOUT_XBOX, &map), "Y"));
    assert(eq(resolve("A", PROMPTS_XBOX, PAD_LAYOUT_NINTENDO, &map), "B"));
    assert(eq(resolve("B", PROMPTS_XBOX, PAD_LAYOUT_NINTENDO, &map), "A"));
    assert(eq(resolve("X", PROMPTS_XBOX, PAD_LAYOUT_NINTENDO, &map), "Y"));
    assert(eq(resolve("Y", PROMPTS_XBOX, PAD_LAYOUT_NINTENDO, &map), "X"));
    assert(eq(resolve("A", PROMPTS_XBOX, PAD_LAYOUT_WESTERN, &map), "A"));
    assert(eq(resolve("B", PROMPTS_XBOX, PAD_LAYOUT_WESTERN, &map), "B"));
    assert(eq(resolve("X", PROMPTS_XBOX, PAD_LAYOUT_WESTERN, &map), "Y"));
    assert(eq(resolve("Y", PROMPTS_XBOX, PAD_LAYOUT_WESTERN, &map), "X"));

    // PlayStation prompts use vector face shapes by pad layout and L1/R1/L2/R2.
    assert(resolve("A", PROMPTS_PLAYSTATION, PAD_LAYOUT_NINTENDO, &map).shape == SHAPE_PS_CIRCLE);
    assert(resolve("B", PROMPTS_PLAYSTATION, PAD_LAYOUT_NINTENDO, &map).shape == SHAPE_PS_CROSS);
    assert(resolve("X", PROMPTS_PLAYSTATION, PAD_LAYOUT_NINTENDO, &map).shape == SHAPE_PS_TRIANGLE);
    assert(resolve("Y", PROMPTS_PLAYSTATION, PAD_LAYOUT_NINTENDO, &map).shape == SHAPE_PS_SQUARE);
    assert(resolve("A", PROMPTS_PLAYSTATION, PAD_LAYOUT_XBOX, &map).shape == SHAPE_PS_CROSS);
    assert(resolve("B", PROMPTS_PLAYSTATION, PAD_LAYOUT_XBOX, &map).shape == SHAPE_PS_CIRCLE);
    assert(resolve("X", PROMPTS_PLAYSTATION, PAD_LAYOUT_XBOX, &map).shape == SHAPE_PS_SQUARE);
    assert(resolve("Y", PROMPTS_PLAYSTATION, PAD_LAYOUT_XBOX, &map).shape == SHAPE_PS_TRIANGLE);
    assert(resolve("A", PROMPTS_PLAYSTATION, PAD_LAYOUT_WESTERN, &map).shape == SHAPE_PS_CROSS);
    assert(resolve("X", PROMPTS_PLAYSTATION, PAD_LAYOUT_WESTERN, &map).shape == SHAPE_PS_TRIANGLE);
    assert(eq(resolve("L", PROMPTS_PLAYSTATION, PAD_LAYOUT_XBOX, &map), "L1"));
    assert(eq(resolve("R", PROMPTS_PLAYSTATION, PAD_LAYOUT_XBOX, &map), "R1"));
    assert(eq(resolve("ZL", PROMPTS_PLAYSTATION, PAD_LAYOUT_XBOX, &map), "L2"));
    assert(eq(resolve("ZR", PROMPTS_PLAYSTATION, PAD_LAYOUT_XBOX, &map), "R2"));
    assert(eq(resolve("L3", PROMPTS_PLAYSTATION, PAD_LAYOUT_XBOX, &map), "L3"));
    assert(eq(resolve("R3", PROMPTS_PLAYSTATION, PAD_LAYOUT_XBOX, &map), "R3"));

    // PC prompts reflect default bindings, preferring keyboard for Y (T instead of LMB) and preserving Ctrl+F.
    assert(eq(resolve("A", PROMPTS_PC, PAD_LAYOUT_XBOX, &map), "E", true));
    assert(eq(resolve("B", PROMPTS_PC, PAD_LAYOUT_XBOX, &map), "SHIFT", true));
    assert(eq(resolve("X", PROMPTS_PC, PAD_LAYOUT_XBOX, &map), "SPACE", true));
    assert(eq(resolve("Y", PROMPTS_PC, PAD_LAYOUT_XBOX, &map), "T", true));
    assert(eq(resolve("L", PROMPTS_PC, PAD_LAYOUT_XBOX, &map), "Q", true));
    assert(eq(resolve("R", PROMPTS_PC, PAD_LAYOUT_XBOX, &map), "R", true));
    assert(eq(resolve("ZL", PROMPTS_PC, PAD_LAYOUT_XBOX, &map), "RMB", true));
    assert(eq(resolve("ZR", PROMPTS_PC, PAD_LAYOUT_XBOX, &map), "F", true));
    assert(eq(resolve("L3", PROMPTS_PC, PAD_LAYOUT_XBOX, &map), "CTRL", true));
    assert(eq(resolve("R3", PROMPTS_PC, PAD_LAYOUT_XBOX, &map), "C", true));
    assert(eq(resolve("RS", PROMPTS_PC, PAD_LAYOUT_XBOX, &map), "Mouse", true));
    assert(eq(resolve("LS", PROMPTS_PC, PAD_LAYOUT_XBOX, &map), "WASD", true));
    assert(eq(resolve("+", PROMPTS_PC, PAD_LAYOUT_XBOX, &map), "TAB", true));
    assert(eq(resolve("-", PROMPTS_PC, PAD_LAYOUT_XBOX, &map), "M", true));
    assert(eq(resolve("up", PROMPTS_PC, PAD_LAYOUT_XBOX, &map), "2", true));
    assert(eq(resolve("down", PROMPTS_PC, PAD_LAYOUT_XBOX, &map), "4", true));
    assert(eq(resolve("sides", PROMPTS_PC, PAD_LAYOUT_XBOX, &map), "1/3", true));
    assert(eq(resolve("Ctrl+F", PROMPTS_PC, PAD_LAYOUT_XBOX, &map), "Ctrl+F", false));

    // Remapped PC bindings update prompts immediately.
    input_map_set_key(&map, B_A, 0, KEY_ENTER);
    input_map_set_key(&map, B_Y, 1, KEY_K);
    input_map_set_key(&map, B_L, 0, KEY_LBRACKET);
    input_map_set_key(&map, B_R, 0, KEY_RBRACKET);
    assert(eq(resolve("A", PROMPTS_PC, PAD_LAYOUT_XBOX, &map), "ENT", true));
    assert(eq(resolve("Y", PROMPTS_PC, PAD_LAYOUT_XBOX, &map), "K", true));
    assert(eq(resolve("L", PROMPTS_PC, PAD_LAYOUT_XBOX, &map), "[", true));
    assert(eq(resolve("R", PROMPTS_PC, PAD_LAYOUT_XBOX, &map), "]", true));

    // If Y is bound only to a mouse button, fall back to that mouse button.
    input_map_set_key(&map, B_Y, 1, KEY_NONE);
    assert(eq(resolve("Y", PROMPTS_PC, PAD_LAYOUT_XBOX, &map), "LMB", true));
}
