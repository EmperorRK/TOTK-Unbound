// The green glue between the parts of an Ultrahand build, not drawn (glue_hide.c).
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

int glue_hide_supported(void);          // 1 on game versions 1.2.1 and 1.4.3
void glue_hide_guest(void);             // at every pad read, under the game's own thread (ov_input.c npad_states)

#ifdef __cplusplus
}
#endif
