// The game's own letters and signs, for the views drawn over its inventory (game_art.cpp). Until they are read, and for
// text the game's font lacks a letter of, the menu's font stands in.
#pragma once
#include <set>
#include <string>

#include "imgui.h"
#include "ui/menu.h"

namespace game_art {

constexpr float TITLE = 76;   // the words on the game's Game Over screen: text of this size is in their font

enum Sign {
    SIGN_ARMOR, SIGN_BOW, SIGN_SHIELD, SIGN_WEAPON, SIGN_MATERIAL, SIGN_FOOD, SIGN_ZONAI, SIGN_KEY, SIGN_SYSTEM,   // the inventory's tabs in order
    SIGN_DEFENSE, SIGN_COLD, SIGN_HEAT, SIGN_FLAME, SIGN_SHOCK, SIGN_LIGHTNING, SIGN_STEALTH, SIGN_ATTACK, SIGN_ATTACK_COLD,
    SIGN_ATTACK_HOT, SIGN_ATTACK_STORM, SIGN_CHARGE, SIGN_CLIMB, SIGN_SWIM, SIGN_GLOOM, SIGN_GLOOM_GUARD, SIGN_GLOW, SIGN_SPEED,
    SIGN_SAND, SIGN_SLIP, SIGN_DIVE, SIGN_RUPEE, SIGN_BATTERY,
    SIGN_HEART, SIGN_REPAIR, SIGN_STAMINA, SIGN_STAMINA_MORE, SIGN_DURABLE, SIGN_DURABLE_MORE, SIGN_ARROWS_THREE, SIGN_ARROWS_FIVE,
    SIGN_ARROW_FAR, SIGN_ARROW_FAST, SIGN_THROW, SIGN_ATTACK_MORE, SIGN_GUARD, SIGN_GUARD_MORE,
    SIGN_ONE_HAND, SIGN_TWO_HANDS, SIGN_SPEAR,   // a weapon's type
    SIGN_COUNT, SIGN_NONE = -1
};

// Adds the letters of a text to those the next wanted() has to hold.
void letters(std::set<unsigned> &all, const char *text);
// Reads the font and the signs on a worker when the scale (pixels per unit of size), the game's language or the letters
// call for it. Once per frame, before anything below. warm() starts the same worker without uploading a GPU texture.
void wanted(const MenuTarget *t, float scale, const std::set<unsigned> &letters);
void warm(float scale, const std::set<unsigned> &letters);
bool upload(const MenuTarget *t);   // pre-uploads the ready atlas to the GPU; true if an upload occurred

// y is the baseline, size in units of the scale; align 0 left, 0.5 middle, 1 right. Returns the width in pixels.
float width(const char *text, float size, bool bold);
float text(ImDrawList *dl, float x, float y, float size, ImU32 color, const char *text, bool bold = false, float align = 0);
void sign(ImDrawList *dl, Sign which, float x, float y, float size, ImU32 color);   // x, y the middle, size in pixels
bool has(Sign which);

}   // namespace game_art
