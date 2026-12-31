// HDR output, between its files: vk_hdr.c (settings, display, which picture is shown), vk_hdr_shader.c (the game's
// shaders), vk_hdr_pass.c (the passes of the present) and vk_hdr_srgb.c (pictures for people without HDR). What the rest of
// the renderer calls is in vk.h.
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
typedef struct { float peak, game, ui, hue; } HdrNits;   // brightness in nits: the display's most, the game's white, the HUD's white; hue 0 to 1
HdrNits vk_hdr_nits(void);                                // from the settings, at once when they change; any thread

// Live HDR presets: 0 = Off (Vanilla defaults), 1..3 = saved user slots (hdr_look1..hdr_look3), 4 = Custom (derived).
int vk_hdr_preset_current(void);         // 0..4
int vk_hdr_preset_last_slot(void);       // 1..3 (which slot Save writes to)
void vk_hdr_preset_apply(int slot);      // 0..3; applies live and saves totk.ini
int vk_hdr_preset_save(int slot);        // 1..3 (0 = last selected slot, or 1); writes current HDR look and saves
#ifdef __cplusplus
}
#endif
