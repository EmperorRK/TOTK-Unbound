// The game's own item grid under our item screens (ui/item_screen.cpp), and the presses that go to it (inv_items.c).
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void inv_items_point(int slot);     // the screen's item in hand, by its place in the pouch: the game's cursor follows
int inv_items_at_target(void);     // a visible item is selected and the game's cursor has reached it
void inv_items_confirm(void);      // confirm the selected original slot only while it remains selected
int inv_items_cursor(void);         // where the game's cursor is now, -1 unknown
int inv_items_popup(void);          // the game's window over the item (Equip, Drop, ...) is open: out of the picture, we draw it

// What stands in that window now, in the game's words and order.
enum { INV_CHOICES = 8 };
typedef struct {
    int count, at;                  // at: the choice the game's cursor is on, -1 none
    char ask[256];                  // the question above the choices, "" without one
    struct { char text[96]; int enabled; uint64_t node; } choice[INV_CHOICES];
} InvChoices;
int inv_items_choices(InvChoices *out);   // 0: no window, or not read yet
// The game's own picture of a weapon, bow or shield, taken from the model as it is, with what is fused to it.
enum { INV_PICTURE = 144 };
typedef struct { char actor[64], part[64]; uint8_t rgba[INV_PICTURE * INV_PICTURE * 4]; } InvPicture;
int inv_items_picture(InvPicture *out);   // the next one that was read; 0 none
void inv_items_need_picture(const char *actor);   // an unfused item whose icon file could not be read: capture it from the game's grid
// Materials being taken in the hand (X, or Hold in the window): A adds one, X puts one back or stops, B goes on playing.
typedef struct {
    int on, count, most;
    char title[64];                 // "Holding:"
} InvHold;
int inv_items_about(int slot, char name[96], char words[512]);   // what the game's panel says about the item in that place; 0 not up yet
int inv_items_hold(InvHold *out);   // out may be NULL; 0 while nothing is being taken
// The System tab: the game's buttons as choices, one with a word beside it ("New"), and what the pad's buttons do.
enum { INV_PAD_LINES = 24 };
typedef struct {
    InvChoices list;
    char badge[INV_CHOICES][24], title[64];
    int lines;
    struct { const char *key; int right; char text[64]; } line[INV_PAD_LINES];   // key: "ZL", "" one more use of the key above; right: the pad's right side
} InvSystem;
int inv_items_system(InvSystem *out);   // out may be NULL; 0 while no button has the cursor: a page of the game is open
void inv_items_choose(int i);       // as if the cursor went there and A was pressed (a click)

// inv_cam.c's side, from the input poll while an item screen has the pad. screen: the inventory's (layout Pouch_00).
void inv_items_step(uint64_t screen, int32_t cursor, int gear);
void inv_items_switch(int system);  // moved to another item/system tab without flashing the game's windows back
void inv_items_leave(void);         // no item tab is up any more
int inv_items_pressing(void);       // the game gets A now

#ifdef __cplusplus
}
#endif
