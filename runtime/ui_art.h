// The game's own letters and signs for the views drawn over its inventory (runtime/ui_art.c): read from the player's
// files, a mod's copy first, and never shipped.
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// A font of the game as a plain .otf or .ttf image; malloc'd, NULL missing. The first two are what it writes its menus with in the
// game's language, the last what it writes Game Over with in every language: Latin and Cyrillic letters alone.
enum { UI_FONT_PLAIN, UI_FONT_BOLD, UI_FONT_GAME_OVER };
uint8_t *ui_art_font(int which, size_t *n);

#define UI_SIGN 108   // a sign's width and height in pixels, brought to it when the file has another size
// The signs of names (textures of the game's common layout archive, up to their "^") as coverage, one byte a pixel, one
// UI_SIGN square after the other; a name the archive does not have stays empty. Returns how many were read.
int ui_art_signs(const char *const *names, int count, uint8_t *out);

// Full-color textures from the game's common layout archive (up to their "^"), scaled to size x size RGBA, one after
// the other; single-channel BC4 textures become white with their channel as alpha. Returns how many were read.
int ui_art_rgba(const char *const *names, int count, uint8_t *out, int size);

#ifdef __cplusplus
}
#endif
