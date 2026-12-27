// Our armor screen in the game's inventory (armor_screen.cpp), and the owned armor it and the settings menu list.
#pragma once
#include <string>
#include <vector>

#include "ui/game_art.h"
#include "ui/menu.h"
#include "wardrobe.h"

namespace armor_screen {

// The armor pouch with what the game's files say about it. A worker reads it anew when the pouch changes; until that is
// done the last one stays.
struct Stock {
    ArmorPouch pouch;
    std::vector<ArmorPiece> pieces;        // by place in the pouch
    std::vector<wardrobe::Group> groups;   // by series
    std::vector<std::string> search;       // what a piece is found by
    std::vector<unsigned char> icons;      // one texture, `across` pictures of `cell` pixels beside each other
    std::vector<char> has_icon;
    int cell, across;
};
extern Stock stock;

bool ready(uint32_t width, uint32_t height);           // the pouch is read; asks for it and follows its changes. Once per frame
bool upload(const MenuTarget *t);                      // pre-builds lists and pre-uploads the armor GPU atlas; true if uploaded
std::string bonus(const char actor[ARMOR_PARTS][ARMOR_ACTOR]);   // the set bonus the three pieces earn, "" none
std::vector<std::string> &favorites(void);   // the series the player marked in the settings menu
bool favorites_save(void);
game_art::Sign sign_of(const char *word);      // the game's sign for an effect, SIGN_NONE without one
void draw(const MenuTarget *t, bool looking);   // looking: Look mode has the picture, the screen only keeps its pieces on

}   // namespace armor_screen
