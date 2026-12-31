// The menu's side of vk_inv_bg.c, in plain C types for ui/. Any thread.
#pragma once
void inv_bg_look(unsigned page_rgb, float veil, float fade);        // the theme's color; veil: how much of it lies over the world without a picture
void inv_bg_picture(unsigned char *rgba, int w, int h);             // takes the malloc'd pixels; NULL: no picture
