// Colour-vision (colour-blindness) Daltonization filter in linear BT.709 RGB.
// Included by sdr_encode.comp and hdr_encode.comp so it runs with zero extra passes in both SDR and HDR,
// covering the 3D scene and game HUD while leaving the F1 menu and Purah Pad photos untouched.
//
// mode: 0 = off, 1 = protanopia, 2 = deuteranopia, 3 = tritanopia
// strength: 0.0..1.0 (0.10..1.00 from TOTK_COLORBLIND_STRENGTH)

vec3 color_vision_apply(vec3 rgb, int mode, float strength) {
    if (mode <= 0 || strength <= 0.0) return rgb;
    // Hunt-Pointer-Estevez linear BT.709 RGB -> LMS
    float L = dot(rgb, vec3(0.31399022, 0.63951294, 0.04649755));
    float M = dot(rgb, vec3(0.15537241, 0.75789446, 0.08670142));
    float S = dot(rgb, vec3(0.01775239, 0.10944209, 0.87256922));

    // Simulate the missing cone response in LMS space (Viénot / Brettel linear projection)
    vec3 sim_lms;
    if (mode == 1) {
        // Protanopia (L-cone deficiency)
        sim_lms = vec3(1.05118294 * M - 0.05116099 * S, M, S);
    } else if (mode == 2) {
        // Deuteranopia (M-cone deficiency)
        sim_lms = vec3(L, 0.95130920 * L + 0.04866992 * S, S);
    } else {
        // Tritanopia (S-cone deficiency)
        sim_lms = vec3(L, M, -0.86744736 * L + 1.86727089 * M);
    }

    // LMS -> linear BT.709 RGB
    vec3 sim_rgb = vec3(
        dot(sim_lms, vec3( 5.47221206, -4.64196010,  0.16963708)),
        dot(sim_lms, vec3(-1.12524190,  2.29317094, -0.16789520)),
        dot(sim_lms, vec3( 0.02980165, -0.19318073,  1.16364789))
    );

    // Shift the lost colour difference into channels the viewer distinguishes
    vec3 err = rgb - sim_rgb;
    vec3 shift;
    if (mode == 1) {
        shift = vec3(0.0, 0.7 * err.r + err.g, 0.7 * err.r + err.b);
    } else if (mode == 2) {
        shift = vec3(err.r + 0.7 * err.g, 0.0, 0.7 * err.g + err.b);
    } else {
        shift = vec3(err.r + 0.7 * err.b, err.g + 0.7 * err.b, 0.0);
    }

    vec3 corrected = max(rgb + shift, vec3(0.0));
    return mix(rgb, corrected, clamp(strength, 0.0, 1.0));
}
