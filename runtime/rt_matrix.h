// Phase 10C: matrix helpers for the temporal reprojection, apart from the GPU so they can be tested.
//
// Convention, pinned by how hwrt_trace.comp already unprojects:
//     view.x = clip.x / px,  view.y = clip.y / py,  view.z = -clip.w
// so clip = (px * view.x, py * view.y, ?, -view.z). That projection has NO usable z row: its matrix is singular, so it
// cannot be inverted (measured - the naive VP inversion test failed exactly there). The camera inverse is also not needed,
// because the view matrix is rigid: its inverse is the transposed basis with the camera position, which is what these
// helpers build instead.
//
// Column-major like GLSL/Vulkan: m[col * 4 + row].
#ifndef RT_MATRIX_H
#define RT_MATRIX_H

#include <math.h>

typedef struct {
    float basis[9];     // world basis: column i is the camera's world-space axis i = transpose of the view rotation
    float pos[3];       // camera position in world space
} RtCamInv;

// The rigid inverse of a view matrix: world = basis * view + pos.
static inline void rt_cam_inv_from_rows(RtCamInv *out, const float *rows) {
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) out->basis[c * 3 + r] = rows[r * 4 + c];   // transpose of the rotation
    const float t[3] = {rows[3], rows[7], rows[11]};
    for (int r = 0; r < 3; r++) {
        float s = 0.0f;
        for (int c = 0; c < 3; c++) s += out->basis[r * 3 + c] * t[c];
        out->pos[r] = -s;
    }
}

#endif
