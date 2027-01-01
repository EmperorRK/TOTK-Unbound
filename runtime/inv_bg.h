// The menu's side of vk_inv_bg.c, in plain C types for ui/. Any thread.
#pragma once
void inv_bg_look(unsigned page_rgb, float veil, float fade);        // the theme's color; veil: how much of it lies over the world without a picture
void inv_bg_picture(unsigned char *rgba, int w, int h);             // takes the malloc'd pixels; NULL: no picture
// What the screen has to do itself. COVER: nothing stands in front on this tab, or not yet, so it draws the background.
// PLAIN: Link is there and the background cannot go behind him; only the default colors can be read over the world.
enum { INV_BG_BEHIND, INV_BG_COVER, INV_BG_PLAIN };
int inv_bg_state(void);
