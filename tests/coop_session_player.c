// The session of a game (runtime/coop_session.c) without the game: what coop_session_test.py starts several of.
//   coop_session_player <name> host:<port>|join:<address>:<port>
// It says "E 1 <name>" twice a second and prints the log and every line that others say.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define rt_game_version declared_const   // here it is chosen when it starts
#include "cfg.h"
#include "coop_difficulty.h"
#include "coop_net.h"
#include "coop_player.h"
#include "coop_session.h"
#include "host.h"
#include "mods.h"
#include "platform/platform.h"
#undef rt_game_version

int rt_game_version = 143;   // or what GAME_VERSION in the environment says
static const char *g_name, *g_what;
void rt_log(const char *fmt, ...) {
    char s[600];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s, sizeof s, fmt, ap);
    va_end(ap);
    printf("%s\n", s), fflush(stdout);
}
static char g_rules[2][8];   // the host's settings, changed by a line "<health> <damage>" on stdin
const char *cfg_get(const char *k) { return !strcmp(k, "TOTK_COOP_ENEMY_HEALTH") ? g_rules[0] : !strcmp(k, "TOTK_COOP_ENEMY_DAMAGE") ? g_rules[1] :
    !strcmp(k, "TOTK_COOP") ? g_what : getenv(k) ? getenv(k) :
    !strcmp(k, "TOTK_COOP_LOCAL_ONLY") ? "1" : !strcmp(k, "TOTK_COOP_PASSWORD") ? "test" : NULL; }
double coop_now(void) { return 100; }
int coop_player_limit(void) { return 4; }
int coop_percent_more(const char *key) { return atoi(cfg_get(key)); }
int mods_count(void) { return 0; }
ModInfo *mods_at(int i) { (void)i; return NULL; }
void coop_line(char *line) { rt_log("heard %s", line); }
size_t coop_player_lines(char *out, size_t cap, int id) {
    static uint64_t next;
    (void)id;
    if (plat_now_ns() < next) return 0;
    next = plat_now_ns() + 500000000ull;
    return (size_t)snprintf(out, cap, "E 1 %s\n", g_name);
}
void coop_progress_promote(void) { rt_log("promoted"); }
void coop_clock_lead(int moons, int rests) { rt_log("leads with %d %d", moons, rests); }
size_t coop_beaten_list(char *o, size_t c, int *from, int ours) { (void)o, (void)c, (void)ours; *from = -1; return 0; }
size_t coop_breaks_list(char *o, size_t c, int *from, int ours) { (void)o, (void)c, (void)ours; *from = -1; return 0; }
int coop_link_probe(int id, char buf[16]) { (void)id, (void)buf; return 0; }
void coop_link_reply(int id, const char *line) { (void)id, (void)line; }
#define NOTHING(name, ...) void name(__VA_ARGS__) {}
#define SILENT(name, ...) size_t name(__VA_ARGS__) { return 0; }
#pragma clang diagnostic ignored "-Wunused-parameter"
NOTHING(coop_chat_reset, void) NOTHING(coop_clock_follow, void) NOTHING(coop_foes_left, void) NOTHING(coop_forget, int id)
NOTHING(coop_link_held, uint64_t since) NOTHING(coop_link_second, void) NOTHING(coop_link_start, int id) NOTHING(coop_moves_left, void)
NOTHING(coop_places_left, int id) NOTHING(coop_player_connected, void) NOTHING(coop_progress_connected, void)
NOTHING(coop_rewards_world, uint32_t id) NOTHING(coop_target_off, void) NOTHING(coop_weather_left, void) NOTHING(coop_weather_role, int reference)
SILENT(coop_chat_take, char *o, size_t c, int id) SILENT(coop_clock_say, char *o, size_t c) SILENT(coop_foes_lines, char *o, size_t c)
SILENT(coop_places_say, char *o, size_t c, int id) SILENT(coop_progress_lines, char *o, size_t c) SILENT(coop_say_take, char *o, size_t c)
SILENT(coop_thrown_lines, char *o, size_t c) SILENT(coop_travelers_lines, char *o, size_t c, int now) SILENT(coop_weather_lines, char *o, size_t c, int all)

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    g_name = argv[1], g_what = argv[2];
    if (getenv("GAME_VERSION")) rt_game_version = atoi(getenv("GAME_VERSION"));
    coop_session_start(!strncmp(g_what, "host:", 5) ? 1 : 2);
    char line[64];
    while (fgets(line, sizeof line, stdin)) {   // until its input ends
        if (*line == '?') rt_log("enemies: health x%.2f, damage x%.2f", coop_difficulty_health(), coop_difficulty_damage());
        else sscanf(line, "%7s %7s", g_rules[0], g_rules[1]);
    }
    return 0;
}
