// The developer console without the game: what each command asks of the port, and who has the keyboard.
//   clang -std=gnu11 -Wall -Werror -I runtime -I <deps>/include tests/dev_console_test.c -o dev_console_test && ./dev_console_test
#include "dev_console.c"

#define CHECK(x) do { if (!(x)) { printf("line %d: %s   (it said: %s)\n", __LINE__, #x, last()); wrong++; } } while (0)
static int wrong;
static const char *last(void) { return dev_console_lines() ? dev_console_line(dev_console_lines() - 1)->text : ""; }

// ---- the port
static int menu, chat, blocked, setting_on, save = 1, benching, saves, env, rupees = 990000;
static float went[3];
static char set_key[4][64], set_value[4][64], dropped[64], spawned[200];
static int sets, dropped_n;
int menu_is_open(void) { return menu; }
int coop_chat_typing(void) { return chat; }
int coop_chat_quick(void) { return 0; }
void input_block(int open) { blocked += open ? 1 : -1; }
int cfg_bool(const char *name) { (void)name; return setting_on; }
int cfg_from_env(const char *name) { (void)name; return env; }
int cfg_save(void) { return saves++, 1; }
const char *cfg_value(const char *name) { return strcmp(name, "TOTK_VSYNC") ? "60" : "1"; }
void cfg_set(const char *name, const char *value) {
    snprintf(set_key[sets % 4], 64, "%s", name), snprintf(set_value[sets++ % 4], 64, "%s", value);
}
const CfgMeta *cfg_meta(const char *key) {
    static const CfgMeta rows[] = {{"FPS_LIMIT", "60", "30|60|120|display", 1, "display"}, {"MENU_FPS", "0", "0..240", 1, "display"}, {"DLSS", "dlaa", "dlaa|quality", 1, "display"},
                                   {"LANG", "", NULL, 0, "language"}};
    for (int i = 0; i < 4; i++) if (!strcasecmp(rows[i].key, key)) return &rows[i];
    return NULL;
}
uint32_t game_flag_hash(const char *name) { return !strcmp(name, "PlayerStatus.CurrentRupee"); }
int game_int_get(uint32_t hash, int32_t *value) { return *value = rupees, save && hash; }
int game_int_set(uint32_t hash, int32_t value) { return rupees = value, hash; }
int spawner_supported(void) { return 1; }
int spawner_link_spot(float spot[3]) { (void)spot; return save; }
const char *spawner_find(const char *typed) { return strcasecmp(typed, "Hylian Shroom") ? NULL : "Item_Mushroom_E"; }
int spawner_drop(const char *actor, const char *fuse, int count) { return snprintf(dropped, 64, "%s", actor), dropped_n = count, !*fuse; }
int spawner_command(const char *line) { return snprintf(spawned, sizeof spawned, "%s", line), 1; }
int teleport_supported(void) { return 1; }
int teleport_here(float at[3]) { at[0] = 1, at[1] = -2, at[2] = 3; return save; }
int teleport_to(const float at[3]) { memcpy(went, at, sizeof went); return save; }
int teleport_back(void) { return 0; }
int teleport_count(void) { return 1; }
int teleport_get(int i, TpPlace *out) { *out = (TpPlace){{7, 8, 9}, "Kakariko Village"}; return !i; }
int world_env_supported(void) { return 1; }
int world_state_get(WorldState *out) { out->hour = 13.5f; return save; }
int bench_is_active(void) { return benching; }
void bench_toggle(void) { benching = !benching; }
float bench_elapsed_s(void) { return 3; }
float bench_target_s(void) { return 60; }

static void keyboard(void) {
    dev_console_toggle();
    CHECK(!dev_console_typing() && !blocked);   // it is off
    setting_on = 1;
    dev_console_toggle();
    CHECK(dev_console_typing() == 1 && blocked == 1);
    dev_console_ready(), dev_console_ready();
    CHECK(dev_console_typing() == 2);
    setting_on = 0;   // switched off by a command: it can still be closed
    dev_console_toggle();
    CHECK(!dev_console_typing() && !blocked);
    dev_console_close(), dev_console_ready();
    CHECK(!dev_console_typing() && !blocked);
    dev_console_allow();
    menu = 1, dev_console_toggle();
    CHECK(!dev_console_typing());
    menu = 0, chat = 1, dev_console_toggle();
    CHECK(!dev_console_typing() && !blocked);
    chat = 0;
}

static void moving(void) {
    CHECK(dev_console_run("pos") && !strncmp(last(), "1.0 -2.0 3.0", 12));
    CHECK(dev_console_run("  tp 10 -20.5   30 ") && went[0] == 10 && went[1] == -20.5f && went[2] == 30);
    CHECK(dev_console_run("tp kakariko village") && went[0] == 7);
    went[0] = 0;
    CHECK(!dev_console_run("tp 10 20") && !dev_console_run("tp 1 2 3 4") && !dev_console_run("tp nan 1 2") && !dev_console_run("tp 1 2 3x"));
    CHECK(!dev_console_run("tp") && !dev_console_run("tp back") && !went[0]);
    save = 0;
    CHECK(!dev_console_run("pos") && !dev_console_run("tp 1 2 3") && !dev_console_run("give hylian shroom") && !dev_console_run("time"));
    save = 1;
}

static void giving(void) {
    CHECK(dev_console_run("give rupees 500") && rupees == 990500);
    CHECK(dev_console_run("give rupees 999999") && rupees == 999999);
    CHECK(!dev_console_run("give rupees 0") && rupees == 999999);
    CHECK(dev_console_run("give hylian shroom 5") && !strcmp(dropped, "Item_Mushroom_E") && dropped_n == 5);
    CHECK(dev_console_run("give hylian shroom") && dropped_n == 1);
    CHECK(!dev_console_run("give hylian shroom 21") && !dev_console_run("give moon") && !dev_console_run("give") && dropped_n == 1);
    CHECK(dev_console_run("spawn Enemy_Bokoblin_Junior count=2") && !strcmp(spawned, "Enemy_Bokoblin_Junior count=2"));
}

static void settings(void) {
    sets = saves = 0;
    CHECK(dev_console_run("set fps_limit 120") && !strcmp(set_key[0], "TOTK_FPS_LIMIT") && !strcmp(set_value[0], "120") && saves == 1);
    CHECK(dev_console_run("set dlss quality") && dev_console_run("set LANG en-US") && strstr(last(), "next start"));
    CHECK(!dev_console_run("set fps_limit 0") && !dev_console_run("set fps_limit 60x") && !dev_console_run("set dlss qual"));
    int before = sets;
    CHECK(dev_console_run("set fps_limit 50") && !dev_console_run("set fps_limit 29") && !dev_console_run("set fps_limit 241"));
    CHECK(!dev_console_run("set dlss 50") && dev_console_run("set menu_fps 45") && !dev_console_run("set menu_fps 241"));
    CHECK(dev_console_run("set fps_limit display") && sets == before + 3);
    sets = before;
    CHECK(!dev_console_run("set nothing 1") && !dev_console_run("set dlss") && !dev_console_run("set") && sets == 3);
    CHECK(dev_console_run("get fps_limit") && strstr(last(), "fps_limit = 60"));
    CHECK(!dev_console_run("get nothing") && !dev_console_run("get"));
    sets = 0;
    CHECK(dev_console_run("time") && !strcmp(last(), "13:30"));
    CHECK(dev_console_run("time 6:05") && !strcmp(set_value[0], "5") && !strcmp(set_value[1], "6") && !strcmp(set_key[1], "TOTK_WORLD_TIME"));
    CHECK(dev_console_run("time 22") && !strcmp(set_value[2], "0") && !strcmp(set_value[3], "22"));
    CHECK(!dev_console_run("time 24") && !dev_console_run("time 5:60") && !dev_console_run("time noon") && !dev_console_run("time 5:") && sets == 4);
    CHECK(dev_console_run("time game") && !strcmp(set_value[0], "game"));
    env = 1;
    CHECK(!dev_console_run("set fps_limit 30") && sets == 5);
    env = 0;
}

static void lines_and_history(void) {
    CHECK(dev_console_run("bench start") && benching && !dev_console_run("bench start") && benching);
    CHECK(dev_console_run("bench") && dev_console_run("bench stop") && !benching && !dev_console_run("bench stop") && !dev_console_run("bench x"));
    CHECK(!dev_console_run("fly") && !strcmp(dev_console_before(1), "fly") && !strcmp(dev_console_before(2), "bench x"));
    dev_console_run("fly");
    CHECK(!strcmp(dev_console_before(2), "bench x"));   // the same twice counts once
    char out[CONSOLE_LINE];
    CHECK(dev_console_complete("be", out, sizeof out) && !strcmp(out, "bench "));
    CHECK(!dev_console_complete("t", out, sizeof out) && !dev_console_complete("x", out, sizeof out));   // tp and time; none
    char text[600];
    memset(text, 'x', sizeof text), text[599] = 0;
    CHECK(!dev_console_run(text));
    for (int i = 0; i < CONSOLE_LINES * 2; i++) snprintf(text, sizeof text, "get x%d", i), dev_console_run(text);
    CHECK(dev_console_lines() == CONSOLE_LINES && strstr(last(), "x399"));
    CHECK(!strcmp(dev_console_before(CONSOLE_HISTORY), "get x368") && !dev_console_before(CONSOLE_HISTORY + 1) && !dev_console_before(0));
    CHECK(dev_console_run("help") && dev_console_run("help tp") && !dev_console_run("help x"));
    CHECK(dev_console_run("clear") && !dev_console_lines() && dev_console_run("") && !dev_console_lines());
}

int main(void) {
    keyboard();
    moving();
    giving();
    settings();
    lines_and_history();
    printf("developer console: %s\n", wrong ? "wrong" : "fine");
    return wrong != 0;
}
