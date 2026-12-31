// Our screens in the inventory's tabs for bows, shields, weapons, materials and food (item_screen.cpp).
#pragma once
#include "ui/menu.h"

namespace item_screen {

void warm(uint32_t width, uint32_t height);     // preloads item data, icons, animated sprites and font after a save loads
bool upload(const MenuTarget *t);               // pre-uploads the ready item GPU atlas; true if an upload occurred
void draw(const MenuTarget *t, bool looking);   // looking: Look mode has the picture

}   // namespace item_screen
