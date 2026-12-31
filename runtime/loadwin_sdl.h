// The loading panel shares the game window's SDL video thread and event queue.
#pragma once
#include <SDL3/SDL.h>

int gfx_sdl_ready(void);
int lw_sdl_event(const SDL_Event *event);
void lw_sdl_tick(void);
