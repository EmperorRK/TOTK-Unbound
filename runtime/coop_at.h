// Where the game's code and data are: online play works on two versions of the game, and each has everything somewhere else.
#pragma once
#include "modules.h"

#define VER(v143, v121) (RT_V143 ? (v143) : (v121))
#define MAIN_AT(v143, v121) (0x7000000000ull + VER(v143, v121))   // by its place in main, on 1.4.3 and on 1.2.1
