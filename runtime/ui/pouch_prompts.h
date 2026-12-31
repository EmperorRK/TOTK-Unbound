// Translates Switch button names used by Inventory+ hints into the active prompt style (Switch, Xbox, PlayStation, PC)
// and current keyboard/mouse bindings. Pure logic with no UI/rendering dependency so unit tests can cover it directly.
#pragma once

#include <stdio.h>
#include <string.h>

extern "C" {
#include "input_map.h"
}

namespace pouch_prompts {

enum Shape {
    SHAPE_TEXT,
    SHAPE_PS_CIRCLE,
    SHAPE_PS_CROSS,
    SHAPE_PS_TRIANGLE,
    SHAPE_PS_SQUARE,
};

struct Prompt {
    Shape shape;
    char label[24];
    bool pc_key;
};

inline bool is_mouse_key(int key) { return key >= KEY_MOUSE_L && key <= KEY_MOUSE_X2; }

// Short ASCII keycap label matching tools/button_icons.py PC_LABELS so game_art's bold font always renders it.
inline const char *pc_key_label(int key, char buf[16]) {
    if (key >= KEY_A && key <= KEY_Z) {
        buf[0] = (char)('A' + (key - KEY_A)), buf[1] = 0;
        return buf;
    }
    if (key >= KEY_0 && key <= KEY_9) {
        buf[0] = (char)('0' + (key - KEY_0)), buf[1] = 0;
        return buf;
    }
    if (key >= KEY_NUM0 && key <= KEY_NUM9) {
        buf[0] = 'N', buf[1] = (char)('0' + (key - KEY_NUM0)), buf[2] = 0;
        return buf;
    }
    switch (key) {
    case KEY_SPACE: return "SPACE";
    case KEY_TAB: return "TAB";
    case KEY_LSHIFT:
    case KEY_RSHIFT: return "SHIFT";
    case KEY_LCTRL:
    case KEY_RCTRL: return "CTRL";
    case KEY_LALT: return "ALT";
    case KEY_UP: return "UP";
    case KEY_DOWN: return "DOWN";
    case KEY_LEFT: return "LEFT";
    case KEY_RIGHT: return "RIGHT";
    case KEY_MOUSE_L: return "LMB";
    case KEY_MOUSE_R: return "RMB";
    case KEY_MOUSE_M: return "MMB";
    case KEY_MOUSE_X1: return "M4";
    case KEY_MOUSE_X2: return "M5";
    case KEY_ENTER: return "ENT";
    case KEY_BACKSPACE: return "BKSP";
    case KEY_CAPSLOCK: return "CAPS";
    case KEY_INSERT: return "INS";
    case KEY_DELETE: return "DEL";
    case KEY_HOME: return "HOME";
    case KEY_END: return "END";
    case KEY_PAGEUP: return "PGUP";
    case KEY_PAGEDOWN: return "PGDN";
    case KEY_NUM_ADD: return "+";
    case KEY_NUM_SUB: return "-";
    case KEY_NUM_MUL: return "*";
    case KEY_NUM_DIV: return "/";
    case KEY_NUM_DECIMAL: return ".";
    case KEY_MINUS: return "-";
    case KEY_EQUALS: return "=";
    case KEY_LBRACKET: return "[";
    case KEY_RBRACKET: return "]";
    case KEY_SEMICOLON: return ";";
    case KEY_APOSTROPHE: return "'";
    case KEY_COMMA: return ",";
    case KEY_PERIOD: return ".";
    case KEY_SLASH: return "/";
    case KEY_BACKSLASH: return "\\";
    case KEY_GRAVE: return "`";
    default: break;
    }
    const char *raw = input_key_name(key);
    if (!raw || !*raw) return "";
    size_t i = 0;
    for (; raw[i] && i + 1 < 16; i++) buf[i] = raw[i] >= 'a' && raw[i] <= 'z' ? (char)(raw[i] - 'a' + 'A') : raw[i];
    buf[i] = 0;
    return buf;
}

// First bound key for an action; when prefer_keyboard is true (Y in menus/text, matching tools/button_icons.py
// PC_TEXT_KEYS), a keyboard key wins over a mouse button because left click acts as A in menus.
inline int pick_pc_key(const InputMap *map, int action, bool prefer_keyboard) {
    if (!map) return KEY_NONE;
    uint8_t keys[INPUT_BINDING_MAX];
    const int n = input_map_keys_of(map, action, keys, INPUT_BINDING_MAX);
    if (n <= 0) return KEY_NONE;
    if (prefer_keyboard) {
        for (int i = 0; i < n; i++)
            if (!is_mouse_key(keys[i])) return keys[i];
    }
    return keys[0];
}

inline Prompt make_text(const char *s, bool pc_key = false) {
    Prompt p{SHAPE_TEXT, {}, pc_key};
    snprintf(p.label, sizeof p.label, "%s", s ? s : "");
    return p;
}

inline Prompt make_ps(Shape shape) {
    Prompt p{shape, {}, false};
    return p;
}

inline int action_for(const char *name) {
    if (!strcmp(name, "A")) return B_A;
    if (!strcmp(name, "B")) return B_B;
    if (!strcmp(name, "X")) return B_X;
    if (!strcmp(name, "Y")) return B_Y;
    if (!strcmp(name, "L")) return B_L;
    if (!strcmp(name, "R")) return B_R;
    if (!strcmp(name, "ZL")) return B_ZL;
    if (!strcmp(name, "ZR")) return B_ZR;
    if (!strcmp(name, "L3")) return B_STICK_L;
    if (!strcmp(name, "R3")) return B_STICK_R;
    if (!strcmp(name, "+")) return B_PLUS;
    if (!strcmp(name, "-")) return B_MINUS;
    if (!strcmp(name, "up")) return B_UP;
    if (!strcmp(name, "down")) return B_DOWN;
    return -1;
}

inline Prompt resolve(const char *name, int prompts, int pad_layout, const InputMap *map) {
    if (!name || !*name) return make_text("");
    if (prompts == PROMPTS_NINTENDO) return make_text(name);

    const int face = !strcmp(name, "A") ? 0 : !strcmp(name, "B") ? 1 : !strcmp(name, "X") ? 2 : !strcmp(name, "Y") ? 3 : -1;

    if (prompts == PROMPTS_XBOX) {
        if (face >= 0) {
            // Mirrors tools/make_romfs_patches.py Style.traded: Nintendo swaps A<->B and X<->Y, Western swaps X<->Y.
            static const char *const labels[PAD_LAYOUT_COUNT][4] = {
                {"B", "A", "Y", "X"},   // PAD_LAYOUT_NINTENDO
                {"A", "B", "X", "Y"},   // PAD_LAYOUT_XBOX
                {"A", "B", "Y", "X"},   // PAD_LAYOUT_WESTERN
            };
            const int lay = pad_layout >= 0 && pad_layout < PAD_LAYOUT_COUNT ? pad_layout : PAD_LAYOUT_XBOX;
            return make_text(labels[lay][face]);
        }
        if (!strcmp(name, "L")) return make_text("LB");
        if (!strcmp(name, "R")) return make_text("RB");
        if (!strcmp(name, "ZL")) return make_text("LT");
        if (!strcmp(name, "ZR")) return make_text("RT");
        if (!strcmp(name, "+")) return make_text("Menu");
        if (!strcmp(name, "-")) return make_text("View");
        return make_text(name);
    }

    if (prompts == PROMPTS_PLAYSTATION) {
        if (face >= 0) {
            // Mirrors tools/button_icons.py PS_FACE.
            static const Shape shapes[PAD_LAYOUT_COUNT][4] = {
                {SHAPE_PS_CIRCLE, SHAPE_PS_CROSS, SHAPE_PS_TRIANGLE, SHAPE_PS_SQUARE},   // PAD_LAYOUT_NINTENDO
                {SHAPE_PS_CROSS, SHAPE_PS_CIRCLE, SHAPE_PS_SQUARE, SHAPE_PS_TRIANGLE},   // PAD_LAYOUT_XBOX
                {SHAPE_PS_CROSS, SHAPE_PS_CIRCLE, SHAPE_PS_TRIANGLE, SHAPE_PS_SQUARE},   // PAD_LAYOUT_WESTERN
            };
            const int lay = pad_layout >= 0 && pad_layout < PAD_LAYOUT_COUNT ? pad_layout : PAD_LAYOUT_XBOX;
            return make_ps(shapes[lay][face]);
        }
        if (!strcmp(name, "L")) return make_text("L1");
        if (!strcmp(name, "R")) return make_text("R1");
        if (!strcmp(name, "ZL")) return make_text("L2");
        if (!strcmp(name, "ZR")) return make_text("R2");
        if (!strcmp(name, "+")) return make_text("OPT");
        if (!strcmp(name, "-")) return make_text("SHR");
        return make_text(name);
    }

    if (prompts == PROMPTS_PC) {
        if (!strcmp(name, "RS")) return make_text("Mouse", true);
        if (!strcmp(name, "LS")) {
            char b[4][16];
            const int acts[4] = {B_SL_UP, B_SL_LEFT, B_SL_DOWN, B_SL_RIGHT};
            char quad[5] = {};
            bool all_single = true;
            for (int i = 0; i < 4; i++) {
                const int k = pick_pc_key(map, acts[i], false);
                const char *lbl = k != KEY_NONE ? pc_key_label(k, b[i]) : "";
                if (lbl[0] && !lbl[1]) quad[i] = lbl[0];
                else all_single = false;
            }
            return make_text(all_single ? quad : "Move", true);
        }
        if (!strcmp(name, "sides")) {
            char bl[16], br[16], both[24];
            const int kl = pick_pc_key(map, B_LEFT, false), kr = pick_pc_key(map, B_RIGHT, false);
            const char *sl = kl != KEY_NONE ? pc_key_label(kl, bl) : "";
            const char *sr = kr != KEY_NONE ? pc_key_label(kr, br) : "";
            if (*sl && *sr) {
                snprintf(both, sizeof both, "%s/%s", sl, sr);
                return make_text(both, true);
            }
            return make_text(*sl ? sl : *sr ? sr : name, true);
        }
        const int action = action_for(name);
        if (action < 0) return make_text(name);   // non-button literal such as "Ctrl+F"
        const int key = pick_pc_key(map, action, action == B_Y);
        if (key == KEY_NONE) return make_text(name, true);
        char buf[16];
        const char *lbl = pc_key_label(key, buf);
        return make_text(*lbl ? lbl : name, true);
    }

    return make_text(name);
}

}   // namespace pouch_prompts
