// Inventory camera: shots on the inventory Link's bones with smooth transitions (runtime/inv_cam.c).
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// 1 when this build has the inventory camera's patch sites (game 1.2.1 and 1.4.3).
int inv_cam_available(void);
uint64_t inv_doll(void);   // the inventory Link's actor now, 0 without one
int inv_armor_tab(void);    // the armour tab is up and TOTK_ARMOR_BROWSER on: our screen, or the way to it, is drawn
int inv_armor_rows(void);   // our armour screen (ui/armor_screen.cpp) stands in the grid's place
int inv_armor_drawn(void);  // it is also drawn and has the pad: not after a press that closes the inventory
int inv_items_tab(void);    // the item tab our item screen (ui/item_screen.cpp) stands in, ITEM_* of item_pouch.h, -1 none
int inv_items_drawn(void);  // it is also drawn and has the pad, as inv_armor_drawn
int inv_material_scroll(void);   // right stick on the Materials grid: -1 up, 1 down, 0 at rest
unsigned inv_armor_opened(void);   // goes up each time the armour tab, or the screen in it, comes up
struct Cpu;
void inv_cam_item_step(struct Cpu *c);   // each frame: the camera on the item in hand where the game leaves it alone
// The actor name of the armour piece in a pouch slot, 0 when it has none. On the game's thread; keeps every register.
int inv_armor_name(struct Cpu *c, int32_t index, char name[64]);
int inv_armor_pins(void);   // the armour tab's grid takes ZL to pin the piece Link tries on (armor_preview.c)
enum { ARMOR_ACT_NONE, ARMOR_ACT_UP, ARMOR_ACT_DOWN, ARMOR_ACT_LEFT, ARMOR_ACT_RIGHT, ARMOR_ACT_WEAR, ARMOR_ACT_OUTFITS,
       ARMOR_ACT_FIND, ARMOR_ACT_BACK, ARMOR_ACT_SAVE, ARMOR_ACT_KIND_BACK, ARMOR_ACT_KIND_ON,
       ARMOR_ACT_CHAR = 1000 };   // plus the character typed for a name: '\b' takes one back, '\r' ends it
void inv_armor_typing(int on);      // the screen asks for a name: the keyboard types it
int inv_armor_action(void);         // the next press for the screen, ARMOR_ACT_NONE when there is none
void inv_armor_back(int wanted);    // the screen has something open that B closes; else B closes the inventory
int inv_armor_query(char out[64]);  // the words typed to search; 1 while the keyboard types
void inv_armor_query_clear(void);
void inv_armor_tab_want(int tab);   // 0..8 (Armor..System): step L/R to that inventory tab
void inv_item_search_begin(void);   // click the item tab's search field
void inv_item_search_end(void);     // keep the search text but return the keyboard to item controls
int inv_armor_click(float *x, float *y);   // a left click since the last call, in parts of the window
void inv_armor_pointer(float x, float y, int left);   // the free pointer (menu_cursor.c)
int inv_armor_close(void);          // its right button, before it becomes a B: 1 when the screen takes it
void inv_armor_wheel(int notches);
void inv_armor_keys(uint8_t *down);
void inv_armor_input(uint64_t *buttons, int32_t stick[2], int32_t right[2]);
// Follows TOTK_INV_CAM: switches the patch set on or off. Called when the settings change (frame_rate.c).
void inv_cam_live(void);

#ifdef __cplusplus
}
#endif
