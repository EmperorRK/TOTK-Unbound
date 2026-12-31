// HDR output, between its files: vk_hdr.c (settings, display, which picture is shown), vk_hdr_shader.c (the game's
// shaders), vk_hdr_pass.c (the passes of the present) and vk_hdr_srgb.c (pictures for people without HDR). What the rest of
// the renderer calls is in vk.h.
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
typedef struct { float peak, game, ui, hue; } HdrNits;   // brightness in nits: the display's most, the game's white, the HUD's white; hue 0 to 1
HdrNits vk_hdr_nits(void);                                // from the settings, at once when they change; any thread

// The settings of the RenoDX tone mapping can be put into three places (hdr_look1 to hdr_look3) and taken out again while the
// game runs. An empty place, or one that cannot be read, holds the defaults. The caller has totk.ini written.
enum { HDR_LOOKS = 3 };
int vk_hdr_look_now(void);          // the place that holds what is set now; -1: none
int vk_hdr_look_last(void);         // the one used or written last, 0 at the start
void vk_hdr_look_use(int place);
void vk_hdr_look_save(int place);

#ifdef __cplusplus
}
#endif
