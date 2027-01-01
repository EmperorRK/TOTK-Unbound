// The mirrored world on the HUD (mirror_hud.c): which of the game's panes follow the mirrored picture, and the step on
// their matrices. ui_layout.c calls it from its hooks in the pane calculation. The steps need no game
// (tests/mirror_world_test.c).
#pragma once
#include <stdint.h>

// A pane's global matrix m is 3 rows of 4. Both steps work on x and y, where a layout's panes move and turn.

// The pane's place and turn inside its parent, reflected left to right, while what it shows stays readable:
// m = P L becomes P (F L F), F = diag(-1, 1). 0 when the parent has no size, and m is left alone.
static inline int mirror_hud_reflect(const float p[12], float m[12]) {
    float det = p[0] * p[5] - p[1] * p[4];
    if (!(det > 1e-12f || det < -1e-12f)) return 0;
    // R = P F P^-1 reflects at the parent's own up axis through its origin
    float a = -(p[0] * p[5] + p[1] * p[4]) / det, b = 2 * p[0] * p[1] / det, c = -2 * p[4] * p[5] / det, d = -a;
    float x = m[3] - p[3], y = m[7] - p[7], m0 = m[0], m1 = m[1], m4 = m[4], m5 = m[5];
    m[3] = p[3] + a * x + b * y, m[7] = p[7] + c * x + d * y;
    m[0] = -(a * m0 + b * m4), m[4] = -(c * m0 + d * m4);
    m[1] = a * m1 + b * m5, m[5] = c * m1 + d * m5;
    return 1;
}

// What the pane shows, itself turned left to right around its middle.
static inline void mirror_hud_flip(float m[12]) { m[0] = -m[0], m[4] = -m[4], m[8] = -m[8]; }

// A piece of a line, by the two corners across its start: at the other side, and swapped, so that the piece keeps its turn.
static inline void mirror_hud_line(float a[2], float b[2]) {
    float x = a[0], y = a[1];
    a[0] = -b[0], a[1] = b[1];
    b[0] = -x, b[1] = y;
}

int mirror_hud_active(void);              // the hooks are needed
void mirror_hud_frame(void);              // on the thread that reads the pad: finds the panes
int mirror_hud_has(uint64_t pane);        // this pane's matrix is to be computed afresh
void mirror_hud_step(uint64_t pane, const float *parent, float *m);   // onto that fresh matrix
