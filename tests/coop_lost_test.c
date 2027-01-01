// What a lost duel does: the three endings, how long they last, and the words on the Game Over screen, there only for a duel.
//   clang -std=gnu2x -Iruntime tests/coop_lost_test.c -o <out>, then run it
#include <assert.h>
#include <stdio.h>
#include <uchar.h>

#include "../runtime/coop_lost.c"

static uint64_t clock_ms = 100000;
static const char *setting, *said = "YOU LOST";
static int life = 8, screen_there = 1, dying;
static unsigned fell, died;
static struct { uint8_t bytes[0x180]; uint16_t text[20]; } pane[2];

uint64_t plat_now_ns(void) { return clock_ms * 1000000; }
const char *cfg_get(const char *name) { return strcmp(name, "TOTK_COOP_DUEL_END") ? NULL : setting; }
const char *ui_text(UiTextId id) { (void)id; return said; }
void rt_log(const char *f, ...) { (void)f; }
int plat_mem_read(uint64_t a, void *out, size_t n) { memcpy(out, (void *)(uintptr_t)a, n); return 1; }
void coop_put(uint64_t at, const void *v, size_t n) { memcpy((void *)(uintptr_t)at, v, n); }
unsigned coop_deaths(void) { return died; }
unsigned coop_down_token(void) { return fell; }
int coop_death_active(void) { return dying; }
int game_player_life(int *q, int *most) { *q = life; if (most) *most = 40; return life > 0; }
int game_player_life_loose(int *q) { *q = life; return 1; }
int game_player_life_set(int q) { life = q; return 1; }
uint64_t menu_ui_made(const char *layout) { return !strcmp(layout, "GameOver_00") && screen_there; }
uint64_t menu_ui_find(uint64_t s, const char *part, const char *name) {
    (void)s, (void)part;
    return !strcmp(name, "T_GameOver_00") ? (uint64_t)(uintptr_t)&pane[0] : !strcmp(name, "T_GameOver_01") ? (uint64_t)(uintptr_t)&pane[1] : 0;
}

static void game_writes(const char16_t *text) {
    for (int i = 0; i < 2; i++) {
        uint64_t at = (uint64_t)(uintptr_t)pane[i].text;
        uint16_t fit = 18, n = 0;
        while (text[n]) pane[i].text[n] = text[n], n++;
        pane[i].text[n] = 0;
        memcpy(pane[i].bytes + TEXT_AT, &at, 8), memcpy(pane[i].bytes + TEXT_FIT, &fit, 2), memcpy(pane[i].bytes + TEXT_LENGTH, &n, 2);
        memset(pane[i].bytes + TEXT_STATE, 0, 2), pane[i].bytes[PANE_STATE] = 0xff;
    }
}
static int says(const char16_t *text) {
    uint16_t n = 0, is;
    while (text[n]) n++;
    for (int i = 0; i < 2; i++) {
        memcpy(&is, pane[i].bytes + TEXT_LENGTH, 2);
        if (is != n || memcmp(pane[i].text, text, (n + 1u) * 2)) return 0;
    }
    return 1;
}
static void step(int ms) { clock_ms += (uint64_t)ms, coop_lost_tick(1); }

int main(void) {
    game_writes(u"Game Over");

    step(16), assert(!coop_lost_respawns());        // never set: as hearts
    assert(coop_lost_blow()), life = 1;             // hearts: he stays, nothing is shown, and they are back
    step(1000), assert(life == 1 && !coop_lost_down() && !coop_lost_safe() && coop_lost_words() == 0);
    step(300), assert(life == 40 && says(u"Game Over"));

    setting = "hearts", step(16), assert(!coop_lost_respawns());
    setting = "respawn", step(16), assert(coop_lost_respawns() && coop_lost_blow()), life = 1;   // down, under the words, and up again
    assert(coop_lost_down() && coop_lost_safe());
    step(2000), assert(coop_lost_words() == 1 && life == 1);
    assert(coop_lost_blow());                                            // one more blow does not keep him down longer
    step(2000), assert(life == 40 && !coop_lost_down() && coop_lost_safe() && coop_lost_words() == 0);
    step(2000), assert(!coop_lost_safe() && says(u"Game Over"));

    assert(coop_lost_blow()), life = 0, died++, step(16);                // something else kills him while he is down
    assert(!coop_lost_down()), step(5000), assert(life == 0 && says(u"Game Over"));

    setting = "gameover", life = 8, step(16), assert(!coop_lost_respawns());
    assert(!coop_lost_blow()), step(16), assert(says(u"YOU LOST"));      // he dies, and the screen says so
    assert(pane[0].bytes[TEXT_STATE] == TEXT_NEW && pane[0].bytes[PANE_STATE] == 0xef);
    life = 0, died++, dying = 1, step(3000), game_writes(u"Game Over"), step(16), assert(says(u"YOU LOST"));
    dying = 0, life = 12, step(16), assert(says(u"Game Over"));          // back: any other death has the game's words
    life = 0, died++, dying = 1, step(3000), assert(says(u"Game Over"));

    dying = 0, life = 8, step(16), assert(!coop_lost_blow()), fell = 1, life = 1;   // with a rescue offered
    step(5000), assert(says(u"Game Over"));
    fell = 0, life = 12, step(16), fell = 0, step(16), assert(says(u"Game Over"));  // a friend helped him up
    assert(!coop_lost_blow()), fell = 2, life = 1, step(30000), fell = 0, life = 0, step(16);
    assert(says(u"YOU LOST"));                                                      // nobody did
    life = 12, step(2000), assert(says(u"Game Over"));

    said = "負け", assert(!coop_lost_blow()), life = 0, step(16), assert(says(u"YOU LOST") && !strcmp(coop_lost_text(), "YOU LOST"));   // letters its font lacks
    life = 12, step(2000), said = "ПОРАЖЕНИЕ", assert(!coop_lost_blow()), life = 0, step(16), assert(says(u"ПОРАЖЕНИЕ") && coop_lost_text() == said);
    life = 12, step(2000), said = "PERDISTE DE VERDAD ESTA VEZ", assert(!coop_lost_blow()), life = 0, step(16), assert(says(u"YOU LOST"));   // too long
    life = 12, step(2000), said = "DU HAST VERLÖREN", assert(!coop_lost_blow()), life = 0, step(16), assert(says(u"DU HAST VERLÖREN"));
    life = 12, step(2000), screen_there = 0, assert(!coop_lost_blow()), life = 0, step(16);        // no such screen: no harm

    puts("Lost duel: endings, times and the screen's words checked");
    return 0;
}
