// The item tabs of the game's inventory under our own screens. The game keeps doing what an item can do (equip, eat, hold,
// drop, sort) with its own windows; our screen only decides which item its cursor is on.
//
// The grid (screen +0x1e0, then +0xa0 on 1.2.1 and +0xa8 on 1.4.3, then +0x38) shows rows of +0x30 cells, the last being row
// +0x40, with +0x50 rows above and below the middle one, and reuses a few row objects (count +0x58, array +0x60). A row object has its number at +0x38 and its
// cells' buttons at +0x28. Writing the wanted middle row to +0x8c and +0x98 scrolls there, as main+0x1b0800c (1.2.1) does;
// the rows are filled on the next frame. Each button has a node in the screen's list (+0x80, the node's link at the offset in +0x94). The cursor moves
// when the node is reserved in the box control and in the screen, as menu_cursor.c does for the mouse.
#include "inv_items.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "armor_sets.h"
#include "host.h"
#include "gamefile.h"
#include "input.h"
#include "inv_cam.h"
#include "item_pouch.h"
#include "layout.h"
#include "platform/platform.h"
#include "vk.h"

enum {
    SCREEN_LAYOUT = 0x28, SCREEN_NODES = 0x80, SCREEN_LINK = 0x94, SCREEN_RESERVED = 0x150, SCREEN_REQUESTS = 0x175, SCREEN_GRID = 0x1e0,
    SCREEN_BUTTON = 0x6b8, GRID_COLUMNS = 0x30, GRID_LAST = 0x40, GRID_BESIDE = 0x50, GRID_OBJECTS = 0x58, GRID_ARRAY = 0x60,
    GRID_MIDDLE = 0x8c, GRID_WANTED = 0x98, ROW_CELLS = 0x28, ROW_NUMBER = 0x38, MANAGER_BOX = 0x3f8, BOX_CONTROL = 0x28,
    CONTROL_ACTIVE = 0x58, CONTROL_RESERVED = 0x60, NODE_BUTTON = 0x18, BUTTON_LAYOUT = 0x20,
    LAYOUT_ROOT = 0x18, PANE_CHILDREN = 0x20, PANE_LINK = 8, PANE_X = 0x30, PANE_FLAGS = 0x58, PANE_NAME = 0xb0, PANE_CHANGED = 0x10,
    TEXT_AT = 0xd8, MATERIAL_AT = 0xd8, MATERIAL_MAPS = 0x18, MAP_TEXTURE = 8, TEXTURE_SLOT = 8,
};

static uint64_t ptr(uint64_t a) {
    uint64_t p = 0;
    return a >= 0x10000 && plat_mem_read(a, &p, 8) && p >= 0x10000 ? p : 0;
}
static int32_t s32(uint64_t a) {
    int32_t v = 0;
    return a >= 0x10000 && plat_mem_read(a, &v, 4) ? v : 0;
}
static void put(uint64_t a, const void *v, size_t n) {
    if (mem_guest_readable(a, n)) memcpy((void *)(uintptr_t)a, v, n);
}

static uint64_t node_of(uint64_t screen, uint64_t button) {
    const uint64_t head = screen + SCREEN_NODES;
    const int32_t link = s32(screen + SCREEN_LINK);
    uint64_t at = ptr(head + 8);
    for (int i = 0; at && at != head && i < 600; i++, at = ptr(at + 8))
        if (ptr(at - (uint64_t)link + NODE_BUTTON) == button) return at - (uint64_t)link;
    return 0;
}

// Brings the game's cursor to a place in the pouch: one step per call, since a row further off is filled a frame later.
static const char *lead(uint64_t screen, int slot) {
    const uint64_t grid = ptr(ptr(ptr(screen + SCREEN_GRID) + (RT_V143 ? 0xa8 : 0xa0)) + 0x38);
    const int32_t columns = s32(grid + GRID_COLUMNS), last = s32(grid + GRID_LAST), beside = s32(grid + GRID_BESIDE), objects = s32(grid + GRID_OBJECTS);
    if (!grid || columns < 1 || columns > 16 || beside < 0 || beside > 8 || objects < 1 || objects > 32) return "no grid";
    const int32_t row = slot / columns, middle = s32(grid + GRID_MIDDLE);
    int32_t want = row < middle - beside ? row + beside : row > middle + beside ? row - beside : middle;
    if (want > last - beside) want = last - beside;
    if (want < beside) want = beside;
    if (want != middle) {
        put(grid + GRID_WANTED, &want, 4), put(grid + GRID_MIDDLE, &want, 4);
        return "scrolls";
    }
    const uint64_t array = ptr(grid + GRID_ARRAY);
    for (int i = 0; i < objects; i++) {
        const uint64_t object = ptr(array + 8ull * (uint64_t)i);
        if (!object || s32(object + ROW_NUMBER) != row) continue;
        const uint64_t button = ptr(ptr(object + ROW_CELLS) + 8ull * (uint64_t)(slot % columns)), node = button ? node_of(screen, button) : 0;
        const uint64_t control = ptr(ptr(ptr(MOD_MAIN_BASE + (RT_V143 ? 0x3acf960ull : 0x471ae40ull)) + MANAGER_BOX) + BOX_CONTROL);
        if (!node || !control || !mem_guest_readable(control + CONTROL_RESERVED, 8) || !mem_guest_readable(screen + SCREEN_REQUESTS, 1)) return "no node";
        put(screen + SCREEN_BUTTON, &button, 8);
        put(control + CONTROL_RESERVED, &node, 8);
        put(screen + SCREEN_RESERVED, &node, 8);
        __atomic_fetch_or((uint8_t *)(uintptr_t)(screen + SCREEN_REQUESTS), (uint8_t)4, __ATOMIC_SEQ_CST);
        return "asked";
    }
    return "row not filled";
}

// The pane right below another with that name.
static uint64_t child(uint64_t pane, const char *name) {
    const uint64_t head = pane + PANE_CHILDREN;
    uint64_t link = pane ? ptr(head + 8) : 0;
    for (int i = 0; i < 64 && link && link != head; i++, link = ptr(link + 8)) {
        char is[25] = "";
        if (plat_mem_read(link - PANE_LINK + PANE_NAME, is, sizeof is - 1) && !strcmp(is, name)) return link - PANE_LINK;
    }
    return 0;
}
static int shows(uint64_t pane) {
    uint8_t flags = 0, alpha = 0;
    return pane && plat_mem_read(pane + PANE_FLAGS, &flags, 1) && plat_mem_read(pane + PANE_FLAGS + 1, &alpha, 1) && (flags & 1) && alpha;
}

// The windows over the grid: what can be done with the item, and how the items are sorted now. Both are always there; the
// pane they fade with, N_InOut_00, is clear while they are closed. The second only tells: Y sorts at once and the pad stays
// with the grid.
static uint64_t window_of(uint64_t screen, const char *name) {
    return child(child(ptr(ptr(screen + SCREEN_LAYOUT) + LAYOUT_ROOT), "N_InOutSystem_00"), name);
}

static void move_to(uint64_t window, float x, float y) {
    const float to[2] = {x, y};
    float now[2];
    uint8_t flags;
    if (!window || !plat_mem_read(window + PANE_X, now, 8) || !plat_mem_read(window + PANE_FLAGS, &flags, 1) || (now[0] == x && now[1] == y)) return;
    put(window + PANE_X, to, 8);
    flags |= PANE_CHANGED;
    put(window + PANE_FLAGS, &flags, 1);
}
#define SORT_Y 510.0f       // the sort window's own height in the layout; its x is 0
static uint64_t moved_in;   // the screen whose windows were moved
static void windows_back(void) {
    if (moved_in) move_to(window_of(moved_in, "Pa_ActionWindow_00"), 0, 0), move_to(window_of(moved_in, "Pa_SortWindow_00"), 0, SORT_Y);
    moved_in = 0;
}

static uint64_t down(uint64_t pane, const char *const *path, int n) {
    for (int i = 0; i < n && pane; i++) pane = child(pane, path[i]);
    return pane;
}

// ---- what stands in the item's window: four buttons, each with its text twice (as it is, and gray), and a question above
// them now and then

static PlatMutex lock = PLAT_MUTEX_INIT;   // choices, pictures
static InvChoices choices;
static InvHold hold;
static _Atomic int chosen = -1;

static void text_on(uint64_t pane, char *out, size_t cap) {
    uint16_t units[128];
    const uint64_t at = pane ? ptr(pane + TEXT_AT) : 0;
    size_t n = 0;
    out[0] = 0;
    while (at && n + 1 < sizeof units / sizeof *units && plat_mem_read(at + 2 * n, &units[n], 2) && units[n]) n++;
    utf16_to_utf8(units, n, out, cap);
}
static uint8_t alpha_of(uint64_t pane) {
    uint8_t a = 0;
    return shows(pane) && plat_mem_read(pane + PANE_FLAGS + 1, &a, 1) ? a : 0;
}
static uint64_t node_with_root(uint64_t screen, uint64_t root) {
    const uint64_t head = screen + SCREEN_NODES;
    const int32_t link = s32(screen + SCREEN_LINK);
    uint64_t at = ptr(head + 8);
    for (int i = 0; at && at != head && i < 600; i++, at = ptr(at + 8))
        if (ptr(ptr(ptr(at - (uint64_t)link + NODE_BUTTON) + BUTTON_LAYOUT) + LAYOUT_ROOT) == root) return at - (uint64_t)link;
    return 0;
}
static uint64_t focused(void) {   // the node the game's cursor is on
    return ptr(ptr(ptr(ptr(MOD_MAIN_BASE + (RT_V143 ? 0x3acf960ull : 0x471ae40ull)) + MANAGER_BOX) + BOX_CONTROL) + CONTROL_ACTIVE);
}
static void read_choices(uint64_t screen, uint64_t action) {
    static const char *const to[] = {"N_All_00", "N_InOut_00", "N_Position_00", "N_Pattern_00"};
    static const char *const buttons[] = {"N_LR_02", "N_DecoButton_00", "N_BottonInOut_00", "N_BottonLR_00"};
    static const char *const names[] = {"Pa_Button_00", "Pa_Button_01", "Pa_Button_02", "Pa_Button_03"};
    InvChoices now = {.at = -1};
    const uint64_t pattern = down(action, to, 4), all = down(pattern, buttons, 4);
    const uint64_t ask = child(child(pattern, "N_LR_02"), "N_Text_00");
    if (shows(ask)) text_on(child(ask, "T_Text_00"), now.ask, sizeof now.ask);
    const uint64_t here = focused();
    for (int i = 0; i < 4; i++) {
        const uint64_t button = child(all, names[i]), bright = child(button, "N_Disable_00"), gray = child(button, "N_Disable_01");
        if (!shows(button)) continue;
        char word[sizeof now.choice[0].text];
        text_on(child(bright, "T_Btn_00"), word, sizeof word);
        if (!word[0]) continue;
        const int n = now.count++;
        memcpy(now.choice[n].text, word, sizeof word);
        now.choice[n].enabled = alpha_of(gray) < 128;
        now.choice[n].node = node_with_root(screen, button);
        if (now.choice[n].node && now.choice[n].node == here) now.at = n;
    }
    plat_mutex_lock(&lock);
    if (now.at < 0 && choices.count == now.count) now.at = choices.at;   // between two choices the cursor is on none
    choices = now;
    plat_mutex_unlock(&lock);
}
// While materials are taken in the hand the game counts them beside Link: the pane that fades the count in is clear else.
static void read_hold(uint64_t screen) {
    static const char *const to[] = {"N_InOutSystem_00", "N_DisplayPlayerStatus_00", "N_State_00", "Pa_HaveNum_00", "N_InOut_00"};
    const uint64_t all = down(ptr(ptr(screen + SCREEN_LAYOUT) + LAYOUT_ROOT), to, 5);
    InvHold now = {.on = shows(all)};
    if (now.on) {
        const uint64_t line = child(all, "A_Align_00"), numbers = child(line, "A_Num_00");
        char word[16];
        text_on(child(line, "T_Text_00"), now.title, sizeof now.title);
        text_on(child(numbers, "T_Num_00"), word, sizeof word), now.count = atoi(word);
        text_on(child(numbers, "T_Max_00"), word, sizeof word), now.most = atoi(word);
    }
    if (now.on != hold.on || now.count != hold.count) rt_log("item screen: %s, %d of %d", now.on ? "holding" : "holds nothing now", now.count, now.most);
    plat_mutex_lock(&lock);
    hold = now;
    plat_mutex_unlock(&lock);
}
// What the game's panel says about the item its cursor is on. Its texts carry tags for colors and breaks for its width.
static struct { int slot; char name[96], words[512]; } said = {.slot = -1};
static char prev_panel_name[96];
static uint64_t panel_switched_ns;
static uint64_t below(uint64_t pane, const char *name, int deep) {
    const uint64_t head = pane + PANE_CHILDREN, here = pane ? child(pane, name) : 0;
    if (here || !pane || !deep) return here;
    uint64_t link = ptr(head + 8), found = 0;
    for (int i = 0; i < 64 && link && link != head && !found; i++, link = ptr(link + 8)) found = below(link - PANE_LINK, name, deep - 1);
    return found;
}
static void plain_text(uint64_t pane, char *out, size_t cap) {
    uint16_t in[640], units[512];
    const uint64_t at = pane ? ptr(pane + TEXT_AT) : 0;
    size_t n = 0, all = 0;
    out[0] = 0;
    if (!at) return;
    while (all < sizeof in / sizeof *in && plat_mem_read(at + 2 * all, &in[all], 2)) all++;
    for (size_t i = 0; i < all && in[i] && n < sizeof units / sizeof *units; i++) {
        if (in[i] == 0x0e) i += i + 3 < all ? 3 + in[i + 3] / 2u : 3;
        else if (in[i] == 0x0f) i += 2;
        else if (in[i] >= 0xe000 && in[i] < 0xf900) {   // a button's sign: our font has its letters
            static const char *const signs[] = {"A", "B", "X", "Y", "L", "R", "ZL", "ZR"};
            const int low = in[i] & 0xff, k = in[i] >> 8 != 0xe0 ? -1 : low >= 0x40 && low < 0x48 ? low - 0x40 : low >= 0xa0 && low < 0xa8 ? low - 0xa0 : low >= 0xe0 && low < 0xe8 ? low - 0xe0 : -1;
            const char *word = k < 0 ? "" : signs[k];
            static uint16_t told;
            if (!*word && told != in[i]) told = in[i], rt_log("item screen: no word for the sign %#x", in[i]);
            for (; *word && n < sizeof units / sizeof *units; word++) units[n++] = (uint16_t)*word;
        } else units[n++] = in[i] == '\n' ? ' ' : in[i];
    }
    utf16_to_utf8(units, n, out, cap);
}
static void read_panel(uint64_t screen, int slot) {
    static uint64_t due, of, name, words;
    static int was = -1;
    const uint64_t now = plat_now_ns();
    if (slot != was) was = slot, due = now + 15000000ull;   // the panel follows the cursor a moment later
    if (now < due || slot < 0) return;
    due = now + 45000000ull;
    if (of != screen || !name) {
        const uint64_t panel = below(ptr(ptr(screen + SCREEN_LAYOUT) + LAYOUT_ROOT), "Pa_Info_00", 6);
        of = screen, name = below(panel, "T_Name_00", 6), words = below(panel, "T_Caption_00", 6);
    }
    char a[96], b[512];
    plain_text(name, a, sizeof a), plain_text(words, b, sizeof b);
    // On tab switches, Pa_Info_00 still holds the previous tab's item text for several frames; skip it until it changes.
    if (panel_switched_ns && prev_panel_name[0] && !strcmp(a, prev_panel_name) && now - panel_switched_ns < 250000000ull) {
        due = now + 15000000ull;
        return;
    }
    if (a[0] && strcmp(a, prev_panel_name)) prev_panel_name[0] = 0, panel_switched_ns = 0;
    plat_mutex_lock(&lock);
    said.slot = a[0] ? slot : -1;
    memcpy(said.name, a, sizeof a), memcpy(said.words, b, sizeof b);
    plat_mutex_unlock(&lock);
}
// The System tab. The words for the pad stand in panes named after its buttons, except A, B, X and Y, whose panes have the
// names of another order. ZGW adds two lines for its poses.
static InvSystem page;
static uint64_t page_until;
static void read_system(uint64_t screen, uint64_t now) {
    static const struct { const char *pane, *key; int right; } keys[] = {
        {"Pa_BtnZL_00", "ZL"}, {"Pa_BtnL_00", "L"}, {"Pa_BtnL_01", ""}, {"Pa_BtnMinus_00", "-"}, {"Pa_BtnLStick_01", "LS"}, {"Pa_BtnLStick_00", ""},
        {"Pa_BtnCrossKeyUp_00", "up"}, {"Pa_BtnCrossKeyLR_00", "sides"}, {"Pa_BtnCrossKeyDown_00", "down"}, {"Pa_ZGW_PoseHold_00", ""}, {"Pa_ZGW_PoseReset_00", ""},
        {"Pa_BtnZR_00", "ZR", 1}, {"Pa_BtnR_00", "R", 1}, {"Pa_Plus_00", "+", 1}, {"Pa_BtnX_00", "A", 1}, {"Pa_BtnY_00", "B", 1}, {"Pa_BtnA_00", "X", 1},
        {"Pa_BtnB_00", "Y", 1}, {"Pa_BtnRStick_00", "RS", 1}, {"Pa_BtnRStick_01", "", 1}};
    enum { KEYS = sizeof keys / sizeof *keys };
    static const char *const words[] = {"T_GuideL_00", "T_GuideR_00", "T_GuideOneL_00", "T_GuideOneR_00"};
    static uint64_t of, button[INV_CHOICES], text[KEYS], owner[KEYS], title, due;
    if (of != screen || !button[0]) {
        const uint64_t root = ptr(ptr(screen + SCREEN_LAYOUT) + LAYOUT_ROOT), all = below(child(root, "Pa_SlideList_00"), "N_SystemButton_00", 5), pad = child(root, "Pa_SystemController_00");
        of = screen, due = 0;
        for (int i = 0; i < INV_CHOICES; i++) {
            char name[] = "Pa_Button_00";
            name[11] = (char)('0' + i);
            button[i] = child(all, name);
        }
        title = below(pad, "T_Title_00", 5);
        for (int i = 0; i < KEYS; i++) {
            owner[i] = below(pad, keys[i].pane, 9), text[i] = 0;
            for (int k = *keys[i].key ? 0 : 2; k < 4 && owner[i] && !text[i]; k++)   // a second use has a wider text of its own
                text[i] = below(owner[i], words[k], 3);
        }
    }
    static InvSystem read;
    const uint64_t here = focused();
    if (now >= due) {
        read.list.count = read.lines = 0;
        for (int i = 0; i < INV_CHOICES; i++) {
            const uint64_t bright = child(button[i], "N_Disable_00"), gray = child(button[i], "N_Disable_01"), fresh = child(button[i], "N_New_00");
            char word[sizeof read.list.choice[0].text];
            text_on(child(bright, "T_Btn_00"), word, sizeof word);
            if (!word[0] || !shows(button[i])) continue;
            const int n = read.list.count++;
            memcpy(read.list.choice[n].text, word, sizeof word);
            read.list.choice[n].enabled = alpha_of(gray) < 128, read.list.choice[n].node = node_with_root(screen, button[i]);
            text_on(shows(fresh) ? child(fresh, "T_New_00") : 0, read.badge[n], sizeof read.badge[n]);
        }
        due = now + (read.list.count ? 300000000ull : 30000000ull);
        text_on(title, read.title, sizeof read.title);
        for (int i = 0; i < KEYS; i++) {
            char word[64];
            text_on(shows(owner[i]) && shows(text[i]) ? text[i] : 0, word, sizeof word);
            if (!word[0]) continue;
            read.line[read.lines].key = keys[i].key, read.line[read.lines].right = keys[i].right;
            memcpy(read.line[read.lines++].text, word, sizeof word);
        }
    }
    int at = -1;
    for (int i = 0; i < read.list.count; i++)
        if (read.list.choice[i].node && read.list.choice[i].node == here) at = i;
    plat_mutex_lock(&lock);
    if (at >= 0) read.list.at = at, page_until = now + 150000000ull;   // between two buttons the cursor is on none
    page = read;
    plat_mutex_unlock(&lock);
}
int inv_items_system(InvSystem *out) {
    plat_mutex_lock(&lock);
    const int is = plat_now_ns() < page_until;
    if (out) *out = page;
    plat_mutex_unlock(&lock);
    return is;
}

int inv_items_about(int slot, char name[96], char words[512]) {
    plat_mutex_lock(&lock);
    const int is = said.slot == slot;
    if (is) memcpy(name, said.name, sizeof said.name), memcpy(words, said.words, sizeof said.words);
    plat_mutex_unlock(&lock);
    return is;
}
int inv_items_hold(InvHold *out) {
    plat_mutex_lock(&lock);
    if (out) *out = hold;
    const int on = hold.on;
    plat_mutex_unlock(&lock);
    return on;
}
int inv_items_choices(InvChoices *out) {
    plat_mutex_lock(&lock);
    *out = choices;
    plat_mutex_unlock(&lock);
    return out->count > 0;
}
void inv_items_choose(int i) { atomic_store(&chosen, i); }

// ---- the pictures of weapons, bows and shields: the game takes one of the model of each it has in its grid and keeps it
// as a texture. It is read once it has stood in its cell for a while, since a cell first shows what was there before.

enum { READY_MAX = 24, NEED_MAX = 128 };
static InvPicture *ready;    // ring of captured pictures waiting for the screen
static int r_head, r_tail;
static struct { uint32_t name; int left; uint64_t again; } seen[256];   // left: how often it is still read
static int n_seen;
static struct { uint64_t picture; uint32_t name; uint64_t since; } cell_was[128];
static uint32_t needed_hash[NEED_MAX];   // unfused actors whose icon file could not be read
static int n_needed;

void inv_items_need_picture(const char *actor) {
    if (!actor || !*actor) return;
    const uint32_t h = item_hash(actor);
    plat_mutex_lock(&lock);
    int have = 0;
    for (int i = 0; i < n_needed && !have; i++) have = needed_hash[i] == h;
    if (!have && n_needed < NEED_MAX) needed_hash[n_needed++] = h;
    plat_mutex_unlock(&lock);
}
static int is_needed_picture(const char *actor) {
    const uint32_t h = item_hash(actor);
    plat_mutex_lock(&lock);
    int yes = 0;
    for (int i = 0; i < n_needed && !yes; i++) yes = needed_hash[i] == h;
    plat_mutex_unlock(&lock);
    return yes;
}
static int any_needed_pictures(void) {
    plat_mutex_lock(&lock);
    const int n = n_needed;
    plat_mutex_unlock(&lock);
    return n > 0;
}

int inv_items_picture(InvPicture *out) {
    plat_mutex_lock(&lock);
    const int is = r_head != r_tail;
    if (is) *out = ready[r_head], r_head = (r_head + 1) % READY_MAX;
    plat_mutex_unlock(&lock);
    return is;
}
static uint64_t picture_in(uint64_t button) {
    static const char *const to[] = {"N_Born_00", "N_Invalid_02", "Pa_Icon_00", "N_In_00", "P_IconNormal_00"};
    const uint64_t pane = down(ptr(ptr(button + BUTTON_LAYOUT) + LAYOUT_ROOT), to, 5);
    return pane ? ptr(ptr(ptr(pane + MATERIAL_AT) + MATERIAL_MAPS) + MAP_TEXTURE) : 0;
}
static void read_pictures(uint64_t screen, int tab, uint64_t now) {
    static uint64_t due;
    static ItemPouch pouch;
    static InvPicture scratch;
    static uint8_t *slot_buf;
    enum { SLOT_BUF_MAX = 4 * 1024 * 1024 };
    if (now < due) return;
    due = now + 15000000ull;
    if (!item_pouch_snapshot(tab, &pouch)) return;
    if (!ready && !(ready = calloc(READY_MAX, sizeof *ready))) return;
    const uint64_t grid = ptr(ptr(ptr(screen + SCREEN_GRID) + (RT_V143 ? 0xa8 : 0xa0)) + 0x38), array = ptr(grid + GRID_ARRAY);
    const int32_t columns = s32(grid + GRID_COLUMNS), objects = s32(grid + GRID_OBJECTS);
    if (!grid || columns < 1 || columns > 8 || objects < 1 || objects > 16) return;
    for (int i = 0; i < pouch.count; i++) {
        plat_mutex_lock(&lock);
        const int full = (r_tail + 1) % READY_MAX == r_head;
        plat_mutex_unlock(&lock);
        if (full) return;
        const Item *it = &pouch.item[i];
        const int dynamic = tab == ITEM_KEY && (!strcmp(it->actor, "Obj_Battery_Get") || !strcmp(it->actor, "Parasail"));   // the game picks one of several
        const int fallback = !it->part[0] && (dynamic || is_needed_picture(it->actor));
        if (!it->part[0] && !fallback) continue;   // without a part it is the item's own picture, which we have
        const uint32_t name = item_hash(it->actor) * 31 + item_hash(it->part);
        int k = 0;
        while (k < n_seen && seen[k].name != name) k++;
        if (k == 256 || (k < n_seen && (!seen[k].left || now < seen[k].again))) continue;
        uint64_t button = 0;
        int cell = 0;
        for (int o = 0; o < objects && !button; o++) {
            const uint64_t object = ptr(array + 8ull * (uint64_t)o);
            if (!object || s32(object + ROW_NUMBER) != it->slot / columns) continue;
            cell = o * columns + it->slot % columns;
            button = ptr(ptr(object + ROW_CELLS) + 8ull * (uint64_t)(it->slot % columns));
        }
        const uint64_t picture = button ? picture_in(button) : 0;
        if (!picture) continue;
        if (cell_was[cell].picture != picture || cell_was[cell].name != name) {
            cell_was[cell].picture = picture, cell_was[cell].name = name, cell_was[cell].since = now;
            continue;
        }
        if (now - cell_was[cell].since < (fallback ? 100000000ull : 60000000ull)) continue;
        int format = 0;
        const int id = s32(picture + TEXTURE_SLOT) & 0xfffff;
        int got = 0;
        if (fallback) {   // from a file or render target in the game's grid, in any format we can decode
            if (!slot_buf) slot_buf = malloc(SLOT_BUF_MAX);
            int w = 0, h = 0;
            if (slot_buf && vk_texture_slot_copy(id, slot_buf, SLOT_BUF_MAX, &w, &h, &format))
                got = armor_picture_nvn(format, slot_buf, w, h, scratch.rgba, INV_PICTURE);
        } else got = vk_texture_slot_read(id, INV_PICTURE, INV_PICTURE, scratch.rgba, &format);
        int solid = 0;
        for (int p = 3; got && p < (int)sizeof scratch.rgba; p += 4) solid += scratch.rgba[p] > 128;
        if (k == n_seen) seen[n_seen].name = name, seen[n_seen++].left = fallback ? 1 : 2;
        if (!got || solid < 200 || (!fallback && solid > INV_PICTURE * INV_PICTURE * 9 / 10)) {   // a picture of its base weapon stands in until the game took this one
            seen[k].again = now + 60000000ull;
            continue;
        }
        seen[k].again = now + 500000000ull;   // once more, in case the fused part finished a frame later
        seen[k].left--;
        rt_log("item screen: the game's picture of %s + %s: slot %x, format %#x, %d texels", it->actor, it->part, s32(picture + TEXTURE_SLOT), format, solid);
        memcpy(scratch.actor, it->actor, sizeof scratch.actor), memcpy(scratch.part, it->part, sizeof scratch.part);
        plat_mutex_lock(&lock);
        ready[r_tail] = scratch;
        r_tail = (r_tail + 1) % READY_MAX;
        plat_mutex_unlock(&lock);
    }
}

static _Atomic int wanted = -1, popup, cursor_at = -1;
static _Atomic int requested = -1;
static int confirm = -1, pressing;
static uint64_t next, confirm_until;

void inv_items_point(int slot) { atomic_store(&wanted, slot); }
int inv_items_at_target(void) {
    const int slot = atomic_load(&wanted);
    return slot >= 0 && slot == atomic_load(&cursor_at);
}
int inv_items_cursor(void) { return atomic_load(&cursor_at); }
int inv_items_popup(void) { return atomic_load(&popup); }
void inv_items_switch(int system) {
    atomic_store(&wanted, -1), atomic_store(&popup, 0), atomic_store(&cursor_at, -1);
    atomic_store(&requested, -1);
    confirm = -1, pressing = 0;
    next = 0;   // step immediately on this frame so the new tab's state (e.g. System buttons) is ready before drawing
    plat_mutex_lock(&lock);
    if (said.name[0]) memcpy(prev_panel_name, said.name, sizeof prev_panel_name), panel_switched_ns = plat_now_ns();
    hold.on = 0, said.slot = -1, said.name[0] = 0, said.words[0] = 0;
    page_until = system ? plat_now_ns() + 250000000ull : 0;   // grace while focus moves onto System's Save button
    plat_mutex_unlock(&lock);
}
void inv_items_leave(void) {
    inv_items_switch(0);
    windows_back();
}
void inv_items_confirm(void) { atomic_store(&requested, atomic_load(&wanted)); }
int inv_items_pressing(void) { return pressing; }

void inv_items_step(uint64_t screen, int32_t cursor, int gear) {
    const uint64_t now = plat_now_ns();
    if (now < next) return;   // once a frame is enough; the pad is read more often
    next = now + 15000000ull;
    atomic_store(&cursor_at, cursor);
    if (inv_items_tab() == ITEM_SYSTEM) {
        read_system(screen, now);
        if (pressing) pressing--;
        const int pick = atomic_exchange(&chosen, -1);
        if (pick >= 0 && pick < page.list.count && menu_ui_focus_to(page.list.choice[pick].node)) pressing = 5;
        return;
    }
    const uint64_t action = window_of(screen, "Pa_ActionWindow_00");
    const int window = shows(child(child(action, "N_All_00"), "N_InOut_00"));
    moved_in = screen;
    move_to(action, -9000, -9000);   // out of the picture on both axes so horizontal slide animations cannot flash it back
    if (window) read_choices(screen, action);
    read_hold(screen);
    if (inv_items_tab() >= ITEM_ZONAI) read_panel(screen, cursor);
    if (gear || inv_items_tab() == ITEM_KEY || any_needed_pictures()) read_pictures(screen, inv_items_tab(), now);
    move_to(window_of(screen, "Pa_SortWindow_00"), gear ? 955 : 1265, SORT_Y - 560);   // it comes in at the left edge, over our list
    if (atomic_exchange(&popup, window) != window) pressing = 0, rt_log("item screen: the game's window %s", window ? "opens" : "closes");
    if (window) {
        atomic_store(&requested, -1);
        confirm = -1;
        if (pressing) pressing--;
        const int pick = atomic_load(&chosen);
        if (pick >= 0 && pick < choices.count && (!choices.choice[pick].node || menu_ui_focus_to(choices.choice[pick].node))) {
            if (choices.choice[pick].node) pressing = 5;
            atomic_store(&chosen, -1);
        }
        return;
    }
    atomic_store(&chosen, -1);
    if (pressing) pressing--;
    const int request = atomic_exchange(&requested, -1);
    if (request >= 0) confirm = request, confirm_until = now + 1000000000ull;
    const int slot = atomic_load(&wanted);
    if (confirm != slot) confirm = -1;
    if (slot < 0 || slot != cursor) pressing = 0;
    const char *way = "there";
    if (slot >= 0 && slot != cursor) way = lead(screen, slot);
    else if (confirm >= 0) pressing = 5, confirm = -1;
    if (confirm >= 0 && now > confirm_until) {
        rt_log("item screen: A got nowhere, the cursor is at %d and should be at %d (%s)", cursor, slot, way);
        confirm = -1;
    }
}
