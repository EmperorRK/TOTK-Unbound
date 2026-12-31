// The Achievements page and the pop-up (ui/achievements_ui.cpp).
#pragma once
#include "ui/menu.h"

void tab_achievements(float scale);
bool ach_popup_live(void);                            // there is one to draw; takes the next note when its turn has come
void ach_popup_draw(const MenuTarget *t, float scale);
