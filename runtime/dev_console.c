// In-game developer console core (dev_console.h).
// Compiles cleanly both in the full runtime and standalone (DEV_CONSOLE_STANDALONE) for unit tests.
#include "dev_console.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef DEV_CONSOLE_STANDALONE
#include "bench.h"
#include "cfg.h"
#include "game_flags.h"
#include "host.h"
#include "platform/platform.h"
#include "teleport.h"
#include "world_env.h"
#include "world_state.h"
#endif

static volatile int g_cli_enabled;
static volatile int g_open;

static DevConsoleLine g_lines[DEV_CON_MAX_LINES];
static int g_line_head;
static int g_line_count;

static char g_history[DEV_CON_MAX_HISTORY][DEV_CON_LINE_CAP];
static int g_hist_head;
static int g_hist_count;

static void con_log(int level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void con_log(int level, const char *fmt, ...) {
    int slot = (g_line_head + g_line_count) % DEV_CON_MAX_LINES;
    if (g_line_count == DEV_CON_MAX_LINES) {
        g_line_head = (g_line_head + 1) % DEV_CON_MAX_LINES;
    } else {
        g_line_count++;
    }
    g_lines[slot].level = level;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_lines[slot].text, sizeof g_lines[slot].text, fmt, ap);
    va_end(ap);
}

static void hist_push(const char *line) {
    if (!line || !*line) return;
    if (g_hist_count > 0) {
        int last = (g_hist_head + g_hist_count - 1) % DEV_CON_MAX_HISTORY;
        if (!strcmp(g_history[last], line)) return;
    }
    int slot = (g_hist_head + g_hist_count) % DEV_CON_MAX_HISTORY;
    if (g_hist_count == DEV_CON_MAX_HISTORY) {
        g_hist_head = (g_hist_head + 1) % DEV_CON_MAX_HISTORY;
    } else {
        g_hist_count++;
    }
    snprintf(g_history[slot], sizeof g_history[slot], "%s", line);
}

void dev_console_enable_cli(void) { __atomic_store_n(&g_cli_enabled, 1, __ATOMIC_RELAXED); }
int  dev_console_cli_enabled(void) { return __atomic_load_n(&g_cli_enabled, __ATOMIC_RELAXED) != 0; }

int dev_console_enabled(void) {
    if (dev_console_cli_enabled()) return 1;
#ifdef DEV_CONSOLE_STANDALONE
    return 0;
#else
    return cfg_bool("TOTK_DEV_CONSOLE") != 0;
#endif
}

int dev_console_is_open(void) {
    return dev_console_enabled() && __atomic_load_n(&g_open, __ATOMIC_RELAXED) != 0;
}

void dev_console_set_open(int open) {
    __atomic_store_n(&g_open, (open && dev_console_enabled()) ? 1 : 0, __ATOMIC_RELAXED);
}

void dev_console_toggle(void) {
    if (!dev_console_enabled()) return;
    dev_console_set_open(!dev_console_is_open());
}

void dev_console_clear(void) {
    g_line_head = 0;
    g_line_count = 0;
}

int dev_console_line_count(void) { return g_line_count; }

int dev_console_line_get(int index, DevConsoleLine *out) {
    if (!out || index < 0 || index >= g_line_count) return 0;
    *out = g_lines[(g_line_head + index) % DEV_CON_MAX_LINES];
    return 1;
}

int dev_console_history_count(void) { return g_hist_count; }

const char *dev_console_history_get(int index) {
    if (index < 0 || index >= g_hist_count) return NULL;
    return g_history[(g_hist_head + index) % DEV_CON_MAX_HISTORY];
}

// ---- built-in landmarks (minimap coords: east, north, height)
typedef struct { const char *name; float at[3]; } Landmark;
static const Landmark k_landmarks[] = {
    {"lookout",  {-254.0f,   138.0f,  19.0f}},
    {"kakariko", {1836.0f,  -994.0f, 121.0f}},
    {"hateno",   {3360.0f, -2140.0f, 120.0f}},
    {"rito",     {-3640.0f, 1805.0f, 168.0f}},
    {"zora",     {3305.0f,   495.0f, 140.0f}},
    {"goron",    {1660.0f,  2440.0f, 385.0f}},
    {"gerudo",   {-3860.0f,-2960.0f,  43.0f}},
    {"tarrey",   {3980.0f,  1590.0f, 128.0f}},
};

// ---- command table
typedef int (*CmdFn)(int argc, char **argv);
typedef struct { const char *name, *usage, *desc; CmdFn fn; } CmdSpec;

static int cmd_help(int argc, char **argv);
static int cmd_clear(int argc, char **argv);
static int cmd_pos(int argc, char **argv);
static int cmd_tp(int argc, char **argv);
static int cmd_give(int argc, char **argv);
static int cmd_time(int argc, char **argv);
static int cmd_bloodmoon(int argc, char **argv);
static int cmd_collectibles(int argc, char **argv);
static int cmd_get(int argc, char **argv);
static int cmd_set(int argc, char **argv);
static int cmd_bench(int argc, char **argv);

static const CmdSpec k_cmds[] = {
    {"help",         "help [command]",                        "List available commands or show usage",                 cmd_help},
    {"clear",        "clear",                                 "Clear console output",                                  cmd_clear},
    {"pos",          "pos",                                   "Print Link's current coordinates and time/weather",     cmd_pos},
    {"tp",           "tp <x> <y> <z> | tp <place> | tp back", "Teleport Link (lookout, kakariko, hateno, rito, ...)",  cmd_tp},
    {"give",         "give <item|rupee> [count]",             "Grant rupees or inspect/update pouch item count",       cmd_give},
    {"time",         "time [HH:MM|dawn|noon|dusk|midnight|reset]", "Show or override time of day",                     cmd_time},
    {"bloodmoon",    "bloodmoon [status|now]",                "Inspect or arm the Blood Moon flag",                   cmd_bloodmoon},
    {"collectibles", "collectibles",                          "Show Koroks, shrines, lightroots, and rupees",          cmd_collectibles},
    {"get",          "get <key>",                             "Read a runtime setting (e.g. fps_limit)",               cmd_get},
    {"set",          "set <key> <value>",                     "Override a live runtime setting",                       cmd_set},
    {"bench",        "bench [start|stop|status]",             "Control the built-in benchmark recorder",               cmd_bench},
};
enum { NUM_CMDS = (int)(sizeof k_cmds / sizeof *k_cmds) };

static int cmd_help(int argc, char **argv) {
    if (argc >= 2) {
        for (int i = 0; i < NUM_CMDS; i++) {
            if (!strcmp(k_cmds[i].name, argv[1])) {
                con_log(DEV_CON_INFO, "%s — %s", k_cmds[i].usage, k_cmds[i].desc);
                return 1;
            }
        }
        con_log(DEV_CON_ERR, "Unknown command: %s", argv[1]);
        return 0;
    }
    con_log(DEV_CON_INFO, "Developer console commands:");
    for (int i = 0; i < NUM_CMDS; i++) {
        con_log(DEV_CON_INFO, "  %-13s %s", k_cmds[i].name, k_cmds[i].desc);
    }
    return 1;
}

static int cmd_clear(int argc, char **argv) {
    (void)argc; (void)argv;
    dev_console_clear();
    return 1;
}

static int cmd_pos(int argc, char **argv) {
    (void)argc; (void)argv;
#ifdef DEV_CONSOLE_STANDALONE
    con_log(DEV_CON_OK, "pos: (0.0, 0.0, 0.0) [standalone]");
    return 1;
#else
    float at[3] = {0};
    if (!teleport_here(at)) {
        con_log(DEV_CON_WARN, "Position unavailable (load a save first).");
        return 0;
    }
    WorldState ws;
    if (world_state_get(&ws)) {
        int hh = (int)ws.hour;
        int mm = (int)((ws.hour - (float)hh) * 60.0f);
        con_log(DEV_CON_OK, "pos: east %.1f, north %.1f, height %.1f | time %02d:%02d | weather %d",
                at[0], at[1], at[2], hh, mm, ws.weather);
    } else {
        con_log(DEV_CON_OK, "pos: east %.1f, north %.1f, height %.1f", at[0], at[1], at[2]);
    }
    return 1;
#endif
}

static int cmd_tp(int argc, char **argv) {
    if (argc < 2) {
        con_log(DEV_CON_ERR, "Usage: tp <x> <y> <z> | tp <landmark> | tp back");
        return 0;
    }
    if (!strcmp(argv[1], "back")) {
#ifdef DEV_CONSOLE_STANDALONE
        con_log(DEV_CON_OK, "Teleported back [standalone]");
        return 1;
#else
        if (!teleport_back()) {
            con_log(DEV_CON_WARN, "No previous teleport position recorded.");
            return 0;
        }
        con_log(DEV_CON_OK, "Teleported back.");
        return 1;
#endif
    }
    float at[3] = {0};
    if (argc == 2) {
        int found = 0;
        for (size_t i = 0; i < sizeof k_landmarks / sizeof *k_landmarks; i++) {
            if (!strcmp(k_landmarks[i].name, argv[1])) {
                at[0] = k_landmarks[i].at[0];
                at[1] = k_landmarks[i].at[1];
                at[2] = k_landmarks[i].at[2];
                found = 1;
                break;
            }
        }
        if (!found) {
            con_log(DEV_CON_ERR, "Unknown landmark '%s' (try lookout, kakariko, hateno, rito, zora, goron, gerudo, tarrey)", argv[1]);
            return 0;
        }
    } else if (argc >= 4) {
        char *e0 = NULL, *e1 = NULL, *e2 = NULL;
        at[0] = strtof(argv[1], &e0);
        at[1] = strtof(argv[2], &e1);
        at[2] = strtof(argv[3], &e2);
        if ((e0 && *e0) || (e1 && *e1) || (e2 && *e2)) {
            con_log(DEV_CON_ERR, "Invalid coordinates.");
            return 0;
        }
    } else {
        con_log(DEV_CON_ERR, "Usage: tp <x> <y> <z> | tp <landmark> | tp back");
        return 0;
    }
#ifdef DEV_CONSOLE_STANDALONE
    con_log(DEV_CON_OK, "Teleported to (%.1f, %.1f, %.1f) [standalone]", at[0], at[1], at[2]);
    return 1;
#else
    if (!teleport_supported()) {
        con_log(DEV_CON_WARN, "Teleport is not supported on this game version.");
        return 0;
    }
    if (!teleport_to(at)) {
        con_log(DEV_CON_WARN, "Teleport refused (ensure a save is loaded and Link is in the world).");
        return 0;
    }
    con_log(DEV_CON_OK, "Teleported to (%.1f, %.1f, %.1f).", at[0], at[1], at[2]);
    return 1;
#endif
}

static int cmd_give(int argc, char **argv) {
    if (argc < 2) {
        con_log(DEV_CON_ERR, "Usage: give <rupee|item_actor> [count]");
        return 0;
    }
    int count = argc >= 3 ? atoi(argv[2]) : 1;
    if (count <= 0 || count > 999999) {
        con_log(DEV_CON_ERR, "Count must be between 1 and 999999.");
        return 0;
    }
#ifdef DEV_CONSOLE_STANDALONE
    con_log(DEV_CON_OK, "Gave %d x %s [standalone]", count, argv[1]);
    return 1;
#else
    if (!strcmp(argv[1], "rupee") || !strcmp(argv[1], "rupees")) {
        uint32_t h = game_flag_hash("GameData_Rupee");
        int32_t cur = 0;
        if (!game_int_get(h, &cur)) {
            con_log(DEV_CON_WARN, "GameData unavailable (load a save on 1.4.3 first).");
            return 0;
        }
        int32_t next = cur + count;
        if (next > 999999) next = 999999;
        if (!game_int_set(h, next)) {
            con_log(DEV_CON_ERR, "Failed to update rupee count.");
            return 0;
        }
        con_log(DEV_CON_OK, "Rupees: %d -> %d (+%d).", cur, next, count);
        return 1;
    }
    // Search existing material pouch array for the actor name and increment its count.
    uint32_t names_h = game_flag_hash("Pouch.Material.Content.Name");
    uint32_t counts_h = game_flag_hash("Pouch.Material.Content.Count");
    char name[64];
    for (int i = 0; i < 255; i++) {
        if (!game_str_array_get(names_h, i, name)) break;
        if (!strcmp(name, argv[1])) {
            int32_t cur = 0;
            if (game_int_array_get(counts_h, i, &cur)) {
                int32_t next = cur + count;
                if (next > 999) next = 999;
                if (game_int_array_set(counts_h, i, next)) {
                    con_log(DEV_CON_OK, "%s: %d -> %d.", argv[1], cur, next);
                    return 1;
                }
            }
        }
    }
    con_log(DEV_CON_WARN, "Item '%s' not found in material pouch (or GameData unavailable on this version).", argv[1]);
    return 0;
#endif
}

static int parse_time_minutes(const char *arg) {
    if (!strcmp(arg, "dawn")) return 5 * 60;
    if (!strcmp(arg, "morning")) return 8 * 60;
    if (!strcmp(arg, "noon")) return 12 * 60;
    if (!strcmp(arg, "dusk")) return 18 * 60 + 30;
    if (!strcmp(arg, "midnight")) return 0;
    int hh = 0, mm = 0;
    if (sscanf(arg, "%d:%d", &hh, &mm) == 2 && hh >= 0 && hh <= 23 && mm >= 0 && mm <= 59) {
        return hh * 60 + mm;
    }
    char *end = NULL;
    long h = strtol(arg, &end, 10);
    if (end && !*end && h >= 0 && h <= 23) return (int)(h * 60);
    return -1;
}

static int cmd_time(int argc, char **argv) {
    if (argc < 2) {
#ifdef DEV_CONSOLE_STANDALONE
        con_log(DEV_CON_INFO, "Current time: 12:00 [standalone]");
        return 1;
#else
        WorldState ws;
        if (!world_state_get(&ws)) {
            con_log(DEV_CON_WARN, "World time unavailable (load a save first).");
            return 0;
        }
        int hh = (int)ws.hour, mm = (int)((ws.hour - (float)hh) * 60.0f);
        con_log(DEV_CON_INFO, "Current time: %02d:%02d", hh, mm);
        return 1;
#endif
    }
    if (!strcmp(argv[1], "reset")) {
#ifndef DEV_CONSOLE_STANDALONE
        world_env_override(-1, -1);
#endif
        con_log(DEV_CON_OK, "Restored natural time progression.");
        return 1;
    }
    int mins = parse_time_minutes(argv[1]);
    if (mins < 0) {
        con_log(DEV_CON_ERR, "Invalid time '%s' (use HH:MM, 0..23, dawn, noon, dusk, midnight, or reset).", argv[1]);
        return 0;
    }
#ifndef DEV_CONSOLE_STANDALONE
    if (!world_env_supported()) {
        con_log(DEV_CON_WARN, "Time override is not supported on this game version.");
        return 0;
    }
    world_env_override(mins, -1);
#endif
    con_log(DEV_CON_OK, "Time set to %02d:%02d.", mins / 60, mins % 60);
    return 1;
}

static int cmd_bloodmoon(int argc, char **argv) {
    const char *sub = argc >= 2 ? argv[1] : "status";
#ifdef DEV_CONSOLE_STANDALONE
    if (!strcmp(sub, "now")) {
        con_log(DEV_CON_OK, "Blood Moon flag armed [standalone].");
        return 1;
    }
    if (!strcmp(sub, "status")) {
        con_log(DEV_CON_INFO, "Blood Moon active: no [standalone].");
        return 1;
    }
    con_log(DEV_CON_ERR, "Usage: bloodmoon [status|now]");
    return 0;
#else
    uint32_t h = game_flag_hash("WM_BloodyDay");
    if (!strcmp(sub, "status")) {
        int v = game_flag_get(h);
        if (v < 0) {
            con_log(DEV_CON_WARN, "Blood Moon flag unavailable (load a save on 1.4.3 first).");
            return 0;
        }
        con_log(DEV_CON_INFO, "Blood Moon flag (WM_BloodyDay): %s.", v ? "armed" : "off");
        return 1;
    }
    if (!strcmp(sub, "now")) {
        if (!game_flag_set(h, 1)) {
            con_log(DEV_CON_WARN, "Could not set WM_BloodyDay (load a save on 1.4.3 first).");
            return 0;
        }
        con_log(DEV_CON_OK, "Blood Moon armed (WM_BloodyDay = 1). Advance to midnight or use 'time 23:55'.");
        return 1;
    }
    con_log(DEV_CON_ERR, "Usage: bloodmoon [status|now]");
    return 0;
#endif
}

static int cmd_collectibles(int argc, char **argv) {
    (void)argc; (void)argv;
#ifdef DEV_CONSOLE_STANDALONE
    con_log(DEV_CON_INFO, "Collectibles: rupees=0, koroks=0, shrines=0 [standalone]");
    return 1;
#else
    static const struct { const char *label, *flag; } items[] = {
        {"Rupees",      "GameData_Rupee"},
        {"Korok seeds", "KorokCarryProgress"},
        {"Shrines",     "DungeonClearCounter"},
        {"Lightroots",  "CheckPointClearCounter"},
    };
    int any = 0;
    for (size_t i = 0; i < sizeof items / sizeof *items; i++) {
        int32_t val = 0;
        if (game_int_get(game_flag_hash(items[i].flag), &val)) {
            con_log(DEV_CON_INFO, "  %-12s: %d", items[i].label, val);
            any = 1;
        }
    }
    if (!any) {
        con_log(DEV_CON_WARN, "Collectible flags unavailable (load a save on 1.4.3 first).");
        return 0;
    }
    return 1;
#endif
}

static int cmd_get(int argc, char **argv) {
    if (argc < 2) {
        con_log(DEV_CON_ERR, "Usage: get <key>");
        return 0;
    }
#ifdef DEV_CONSOLE_STANDALONE
    con_log(DEV_CON_INFO, "%s = (standalone)", argv[1]);
    return 1;
#else
    char key[96];
    const char *src = argv[1];
    if (strncmp(src, "TOTK_", 5) != 0 && strncmp(src, "totk_", 5) != 0)
        snprintf(key, sizeof key, "TOTK_%s", src);
    else
        snprintf(key, sizeof key, "%s", src);
    for (char *p = key; *p; p++) *p = (char)toupper((unsigned char)*p);
    const char *val = cfg_value(key);
    if (!val) {
        con_log(DEV_CON_WARN, "Unknown setting: %s", key);
        return 0;
    }
    con_log(DEV_CON_INFO, "%s = %s", key, val);
    return 1;
#endif
}

static int cmd_set(int argc, char **argv) {
    if (argc < 3) {
        con_log(DEV_CON_ERR, "Usage: set <key> <value>");
        return 0;
    }
#ifdef DEV_CONSOLE_STANDALONE
    con_log(DEV_CON_OK, "%s = %s [standalone]", argv[1], argv[2]);
    return 1;
#else
    char key[96];
    const char *src = argv[1];
    if (strncmp(src, "TOTK_", 5) != 0 && strncmp(src, "totk_", 5) != 0)
        snprintf(key, sizeof key, "TOTK_%s", src);
    else
        snprintf(key, sizeof key, "%s", src);
    for (char *p = key; *p; p++) *p = (char)toupper((unsigned char)*p);
    if (!cfg_meta(key)) {
        con_log(DEV_CON_ERR, "Unknown setting: %s", key);
        return 0;
    }
    cfg_set(key, argv[2]);
    con_log(DEV_CON_OK, "%s = %s", key, argv[2]);
    return 1;
#endif
}

static int cmd_bench(int argc, char **argv) {
    const char *sub = argc >= 2 ? argv[1] : "status";
#ifdef DEV_CONSOLE_STANDALONE
    con_log(DEV_CON_INFO, "bench %s [standalone]", sub);
    return 1;
#else
    if (!strcmp(sub, "status")) {
        if (bench_is_active())
            con_log(DEV_CON_INFO, "Benchmark running: %.1f / %.1f s (hide=%d, mute=%d)",
                    bench_elapsed_s(), bench_target_s(), bench_should_hide(), bench_should_mute());
        else
            con_log(DEV_CON_INFO, "Benchmark idle (%u completed this session).", bench_runs());
        return 1;
    }
    if (!strcmp(sub, "start")) {
        if (!bench_is_active()) bench_toggle();
        con_log(DEV_CON_OK, "Benchmark started.");
        return 1;
    }
    if (!strcmp(sub, "stop")) {
        bench_cancel();
        con_log(DEV_CON_OK, "Benchmark stop requested.");
        return 1;
    }
    con_log(DEV_CON_ERR, "Usage: bench [start|stop|status]");
    return 0;
#endif
}

int dev_console_exec(const char *line) {
    if (!line) return 0;
    while (*line && isspace((unsigned char)*line)) line++;
    if (!*line) return 1;

    char buf[DEV_CON_LINE_CAP];
    snprintf(buf, sizeof buf, "%s", line);
    size_t len = strlen(buf);
    while (len > 0 && isspace((unsigned char)buf[len - 1])) buf[--len] = 0;
    if (!len) return 1;

    hist_push(buf);
    con_log(DEV_CON_INFO, "> %s", buf);

    char *argv[16];
    int argc = 0;
    char *p = buf;
    while (*p && argc < 16) {
        while (*p && isspace((unsigned char)*p)) p++;
        if (!*p) break;
        if (*p == '"') {
            p++;
            argv[argc++] = p;
            while (*p && *p != '"') p++;
            if (*p) *p++ = 0;
        } else {
            argv[argc++] = p;
            while (*p && !isspace((unsigned char)*p)) p++;
            if (*p) *p++ = 0;
        }
    }
    if (!argc) return 1;

    for (int i = 0; i < NUM_CMDS; i++) {
        if (!strcmp(k_cmds[i].name, argv[0])) {
            return k_cmds[i].fn(argc, argv);
        }
    }
    con_log(DEV_CON_ERR, "Unknown command '%s'. Type 'help' for a list of commands.", argv[0]);
    return 0;
}

int dev_console_complete(const char *prefix, char *out, size_t cap) {
    if (!prefix || !out || cap < 2) return 0;
    size_t plen = strlen(prefix);
    for (int i = 0; i < NUM_CMDS; i++) {
        if (strncmp(k_cmds[i].name, prefix, plen) == 0) {
            snprintf(out, cap, "%s", k_cmds[i].name);
            return 1;
        }
    }
    return 0;
}
