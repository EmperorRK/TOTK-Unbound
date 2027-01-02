// What a lost duel does (TOTK_COOP_DUEL_END), for this game's Link alone, as with every blow of a duel:
//   hearts    he keeps a quarter heart, and a moment later all hearts are back
//   respawn   he falls and lies there under the words YOU LOST, and then is up again on the spot with all hearts
//   gameover  he dies: the game's own Game Over, with YOU LOST in the place of its words. With a rescue offered he is down
//             first (coop_rescue.c), and the screen comes only when nobody helped him up.
//
// The words of the Game Over screen are the texts of two panes, the letters and the glow behind them. The game writes them when it
// builds the layout; ours go into the same buffer, so its font, its light and its movement stay. They are looked at every frame
// of such a death, since the game may write its own again, and go back once he has hearts: any other death says Game Over.
#include "coop_lost.h"

#include <string.h>

#include "cfg.h"
#include "coop_actors.h"
#include "coop_death.h"
#include "coop_game.h"
#include "coop_player.h"
#include "host.h"
#include "input.h"
#include "ui_text.h"

enum { HEARTS, RESPAWN, GAME_OVER };
enum { HEAL_MS = 1200, DOWN_MS = 4000, SAFE_MS = 2000, SETTLE_MS = 1000, FADE_MS = 300, WORDS_MS = 120000 };

static int ending;                          // the setting, for the threads that count the damage
static uint64_t heal_at, down_at, safe_until;   // 0 never
static uint64_t died_at;                    // of a friend's blow, 0 not: the Game Over screen is ours

static uint64_t now_is(uint64_t *of) { return __atomic_load_n(of, __ATOMIC_ACQUIRE); }
static void set(uint64_t *of, uint64_t to) { __atomic_store_n(of, to, __ATOMIC_RELEASE); }

int coop_lost_blow(void) {
    uint64_t now = plat_now_ms();
    if (now_is(&down_at)) return 1;
    switch (__atomic_load_n(&ending, __ATOMIC_ACQUIRE)) {
    case GAME_OVER: set(&died_at, now); return 0;
    case RESPAWN: set(&down_at, now); return 1;
    default: set(&heal_at, now + HEAL_MS); return 1;
    }
}
int coop_lost_respawns(void) { return __atomic_load_n(&ending, __ATOMIC_ACQUIRE) == RESPAWN; }
int coop_lost_down(void) { return now_is(&down_at) != 0; }
int coop_lost_safe(void) { return coop_lost_down() || plat_now_ms() < now_is(&safe_until); }
float coop_lost_words(void) {
    uint64_t at = now_is(&down_at), now = plat_now_ms();
    if (!at || now < at) return 0;
    uint64_t in = now - at, left = in < DOWN_MS ? DOWN_MS - in : 0, near = in < left ? in : left;
    return near < FADE_MS ? (float)near / FADE_MS : 1;
}

// ---- the words on the Game Over screen

// A text pane: where its letters are, how many fit with the 0 behind them, how many there are; and what says that they changed.
enum { TEXT_AT = 0xd8, TEXT_FIT = 0x110, TEXT_LENGTH = 0x112, TEXT_STATE = 0x114, TEXT_NEW = 4, PANE_STATE = 0x5c, PANE_DONE = 0x10 };
enum { WORDS = 64 };
static const char *const panes[2] = {"T_GameOver_00", "T_GameOver_01"};
static uint16_t before[2][WORDS];   // the game's own words

// UTF-8 to the game's UTF-16. The font of that screen has Latin and Cyrillic letters alone, and where a language needs others the
// game itself says Game Over in English: a text with a letter it lacks counts as none.
static int letter(unsigned c) {
    return (c >= 0x20 && c < 0x7f) || (c > 0xa0 && c <= 0xff) || c == 0x152 || c == 0x153 || c == 0x160 || c == 0x161 || c == 0x178 ||
           c == 0x17d || c == 0x17e || c == 0x401 || (c >= 0x404 && c <= 0x408) || (c >= 0x410 && c <= 0x451 && c != 0x450) ||
           (c >= 0x455 && c <= 0x458);
}
static int words_of(const char *text, uint16_t *out) {
    int n = 0;
    for (const uint8_t *s = (const uint8_t *)text; *s; n++) {
        if (n == WORDS - 1) return 0;
        if (*s < 0x80) out[n] = *s++;
        else if ((*s & 0xe0) == 0xc0 && (s[1] & 0xc0) == 0x80) out[n] = (uint16_t)((*s & 0x1f) << 6 | (s[1] & 0x3f)), s += 2;
        else return 0;
        if (!letter(out[n])) return 0;
    }
    out[n] = 0;
    return n;
}
const char *coop_lost_text(void) {
    uint16_t out[WORDS];
    const char *text = ui_text(UI_COOP_YOU_LOST);
    return words_of(text, out) ? text : "YOU LOST";
}
static int length(const uint16_t *words) {
    int n = 0;
    while (words[n]) n++;
    return n;
}
static int text_read(uint64_t pane, uint16_t *out, int *fit) {
    uint64_t at = coop_get64(pane + TEXT_AT);
    uint16_t most = 0, n = 0;
    if (!at || !coop_get(pane + TEXT_FIT, &most, 2) || !coop_get(pane + TEXT_LENGTH, &n, 2) || most < 2 || most > 4096 || n >= most || n >= WORDS ||
        !coop_get(at, out, n * 2u))
        return 0;
    out[n] = 0, *fit = most - 1;
    return 1;
}
static void text_write(uint64_t pane, const uint16_t *words) {   // what the game's own writer does
    uint16_t n = (uint16_t)length(words), state = 0;
    uint8_t done = 0;
    coop_put(coop_get64(pane + TEXT_AT), words, (n + 1u) * 2);
    coop_put(pane + TEXT_LENGTH, &n, 2);
    if (coop_get(pane + TEXT_STATE, &state, 2)) state |= TEXT_NEW, coop_put(pane + TEXT_STATE, &state, 2);
    if (coop_get(pane + PANE_STATE, &done, 1)) done &= (uint8_t)~PANE_DONE, coop_put(pane + PANE_STATE, &done, 1);
}
static void words(int ours) {
    uint64_t screen = menu_ui_made("GameOver_00");
    for (int i = 0; screen && i < 2; i++) {
        uint16_t want[WORDS], has[WORDS];
        uint64_t pane = menu_ui_find(screen, NULL, panes[i]);
        int fit = 0;
        if (!pane || !text_read(pane, has, &fit)) continue;
        if ((!words_of(coop_lost_text(), want) || length(want) > fit) && length(memcpy(want, u"YOU LOST", sizeof u"YOU LOST")) > fit) continue;
        int is = !memcmp(has, want, (length(want) + 1u) * 2);
        if (ours && !is) {
            memcpy(before[i], has, sizeof has);
            text_write(pane, want);
            rt_log("coop: duel: the Game Over screen's %s says so", panes[i]);
        } else if (!ours && is && before[i][0]) text_write(pane, before[i]);
    }
}

// ----

void coop_lost_tick(int in_world) {
    static unsigned deaths;
    const char *is = cfg_get("TOTK_COOP_DUEL_END");
    __atomic_store_n(&ending, is && !strcmp(is, "gameover") ? GAME_OVER : is && !strcmp(is, "respawn") ? RESPAWN : HEARTS, __ATOMIC_RELEASE);
    uint64_t now = plat_now_ms(), heal = now_is(&heal_at), down = now_is(&down_at), died = now_is(&died_at);
    if (deaths != coop_deaths() || !in_world) deaths = coop_deaths(), set(&heal_at, heal = 0), set(&down_at, down = 0);   // something else killed him there
    int life = 0, most = 0;
    if ((heal && now >= heal) || (down && now >= down + DOWN_MS)) {
        if (game_player_life(&life, &most) && most > 0) game_player_life_set(most), rt_log("coop: duel: lost, and all hearts are back");
        set(&heal_at, 0);
        if (down) set(&safe_until, now + SAFE_MS), set(&down_at, 0);
    }
    if (!died) return;
    if (now >= died + SETTLE_MS && in_world && !coop_down_token() && !coop_death_active() && game_player_life_loose(&life) && life > 0) {
        words(0);
        set(&died_at, 0);
    } else if (!coop_down_token() && now < died + WORDS_MS) words(1);   // while a friend may still help him up, nothing is lost
}
