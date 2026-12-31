// The developer console's commands (dev_console.h). Each one does what a menu row or a line of the input script does, with
// the same function, so it works and fails where those do. The text is English only: its readers are developers.
#include "dev_console.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "bench.h"
#include "cfg.h"
#include "coop_chat.h"
#include "frame_rate.h"
#include "game_flags.h"
#include "input.h"
#include "platform/platform.h"
#include "spawner.h"
#include "teleport.h"
#include "ui/menu.h"
#include "world_env.h"
#include "world_state.h"

static int allowed, typing;

void dev_console_allow(void) { __atomic_store_n(&allowed, 1, __ATOMIC_RELAXED); }
int dev_console_allowed(void) { return __atomic_load_n(&allowed, __ATOMIC_RELAXED) || cfg_bool("TOTK_DEV_CONSOLE"); }
int dev_console_typing(void) { return __atomic_load_n(&typing, __ATOMIC_ACQUIRE); }

void dev_console_close(void) {
    if (__atomic_exchange_n(&typing, 0, __ATOMIC_ACQ_REL)) input_block(0);
}

void dev_console_toggle(void) {
    if (dev_console_typing()) {
        dev_console_close();
        return;
    }
    if (!dev_console_allowed() || menu_is_open() || coop_chat_typing() || coop_chat_quick()) return;
    input_block(1);
    __atomic_store_n(&typing, 1, __ATOMIC_RELEASE);
}

void dev_console_ready(void) {
    int opened = 1;
    __atomic_compare_exchange_n(&typing, &opened, 2, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
}

// ---- what it said and what was typed: rings that forget the oldest

static ConsoleLine lines[CONSOLE_LINES];
static char typed[CONSOLE_HISTORY][CONSOLE_LINE];
static unsigned said, asked;   // counts of all there ever were

int dev_console_lines(void) { return said < CONSOLE_LINES ? (int)said : CONSOLE_LINES; }
const ConsoleLine *dev_console_line(int i) { return &lines[(said - (unsigned)dev_console_lines() + (unsigned)i) % CONSOLE_LINES]; }
const char *dev_console_before(int back) {
    return back >= 1 && back <= CONSOLE_HISTORY && (unsigned)back <= asked ? typed[(asked - (unsigned)back) % CONSOLE_HISTORY] : NULL;
}

__attribute__((format(printf, 2, 3))) static int say(ConsoleKind kind, const char *fmt, ...) {   // returns what a command does
    ConsoleLine *l = &lines[said++ % CONSOLE_LINES];
    l->kind = kind;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(l->text, sizeof l->text, fmt, ap);
    va_end(ap);
    return kind != CONSOLE_WRONG;
}

// ---- the commands. rest: what stands behind the name, "" for nothing

typedef struct { const char *name, *usage, *about; int (*run)(const char *rest); } Command;
static const Command *command_named(const char *name);
static int usage(const char *name) { return say(CONSOLE_WRONG, "It goes: %s", command_named(name)->usage); }
static int no_save(void) { return say(CONSOLE_WRONG, "Load a save first."); }

static int all_numbers(const char *text, float *out, int n) {   // exactly n of them, with spaces between
    for (int i = 0; i < n; i++) {
        char *end;
        out[i] = strtof(text, &end);
        if (end == text || (*end && *end != ' ') || !(out[i] > -1e6f && out[i] < 1e6f)) return 0;
        text = end;
    }
    return !text[strspn(text, " ")];
}

static int do_pos(const char *rest) {
    float at[3];
    if (*rest) return usage("pos");
    if (!teleport_here(at)) return no_save();
    return say(CONSOLE_SAID, "%.1f %.1f %.1f   (east, north, height)", at[0], at[1], at[2]);
}

static int do_tp(const char *rest) {
    float at[3];
    TpPlace place;
    if (!*rest) return usage("tp");
    if (!teleport_supported()) return say(CONSOLE_WRONG, "This game version cannot do that.");
    if (!strcmp(rest, "back"))
        return teleport_back() ? say(CONSOLE_DONE, "Back.") : say(CONSOLE_WRONG, "There is no place to go back to.");
    if (!strcmp(rest, "places")) {
        for (int i = 0; i < teleport_count(); i++)
            if (teleport_get(i, &place)) say(CONSOLE_SAID, "%-24s %.1f %.1f %.1f", place.name, place.at[0], place.at[1], place.at[2]);
        return teleport_count() ? 1 : say(CONSOLE_SAID, "No place is saved. The menu's Teleport page saves them.");
    }
    if (!all_numbers(rest, at, 3)) {
        int i = 0;
        while (i < teleport_count() && !(teleport_get(i, &place) && !strcasecmp(place.name, rest))) i++;
        if (i == teleport_count()) return say(CONSOLE_WRONG, "No saved place is called \"%s\". \"tp places\" lists them.", rest);
        memcpy(at, place.at, sizeof at);
    }
    return teleport_to(at) ? say(CONSOLE_DONE, "Going to %.1f %.1f %.1f", at[0], at[1], at[2])
                           : say(CONSOLE_WRONG, "The game refused. Load a save, and leave menus and cutscenes first.");
}

// The words before a number at the end, and that number (1 without one). The game's names have spaces in them.
static void name_and_count(const char *rest, char name[CONSOLE_LINE], int *count) {
    snprintf(name, CONSOLE_LINE, "%s", rest);
    *count = 1;
    char *last = strrchr(name, ' ');
    if (!last || !last[1] || last[1 + strspn(last + 1, "0123456789")]) return;
    *count = atoi(last + 1);
    *last = 0;
}

static int do_give(const char *rest) {
    char name[CONSOLE_LINE];
    int count;
    name_and_count(rest, name, &count);
    if (!*name) return usage("give");
    if (!strcasecmp(name, "rupees")) {
        uint32_t purse = game_flag_hash("PlayerStatus.CurrentRupee");
        int32_t now;
        if (count < 1 || count > 999999) return usage("give");
        if (!game_int_get(purse, &now)) return say(CONSOLE_WRONG, "Rupees need game version 1.4.3 and a loaded save.");
        int32_t then = now + count > 999999 ? 999999 : now + count;
        return game_int_set(purse, then) ? say(CONSOLE_DONE, "Rupees: %d, now %d", now, then) : say(CONSOLE_WRONG, "The game refused.");
    }
    if (count < 1 || count > 20) return say(CONSOLE_WRONG, "1 to 20 at a time.");
    float spot[3];
    if (!spawner_supported()) return say(CONSOLE_WRONG, "This game version cannot do that.");
    if (!spawner_link_spot(spot)) return no_save();
    const char *actor = spawner_find(name);
    if (!actor) return say(CONSOLE_WRONG, "The spawn list has no \"%s\".", name);
    return spawner_drop(actor, "", count) ? say(CONSOLE_DONE, "%d x %s in front of Link", count, actor)
                                          : say(CONSOLE_WRONG, "Too much is asked for at once. Try again in a moment.");
}

static int do_spawn(const char *rest) {
    float spot[3];
    if (!*rest) return usage("spawn");
    if (!spawner_supported()) return say(CONSOLE_WRONG, "This game version cannot do that.");
    if (!spawner_link_spot(spot)) return no_save();
    return spawner_command(rest) ? say(CONSOLE_DONE, "Asked for.") : say(CONSOLE_WRONG, "Not understood, or too much was asked for at once.");
}

// A setting changed as the menu changes it: at once, and kept in totk.ini.
static int change(const char *key, const char *value) {
    if (cfg_from_env(key)) return say(CONSOLE_WRONG, "%s is set in the environment, which wins.", key);
    cfg_set(key, value);
    return cfg_save() || say(CONSOLE_WRONG, "totk.ini could not be written: it counts until the game closes.");
}

static int do_time(const char *rest) {
    WorldState world;
    int hour, minute = 0, end = 0;
    char text[8];
    if (!*rest) {
        if (!world_state_get(&world)) return no_save();
        minute = (int)(world.hour * 60);
        return say(CONSOLE_SAID, "%02d:%02d", minute / 60, minute % 60);
    }
    if (!world_env_supported()) return say(CONSOLE_WRONG, "This game version cannot do that.");
    if (!strcmp(rest, "game")) return change("TOTK_WORLD_TIME", "game") && say(CONSOLE_DONE, "The game's own time.");
    if (sscanf(rest, "%2d:%2d%n", &hour, &minute, &end) != 2) minute = 0, end = 0, sscanf(rest, "%2d%n", &hour, &end);
    if (!end || rest[end] || hour < 0 || hour > 23 || minute < 0 || minute > 59) return usage("time");
    snprintf(text, sizeof text, "%d", minute);
    if (!change("TOTK_WORLD_TIME_MIN", text)) return 0;
    snprintf(text, sizeof text, "%d", hour);
    return change("TOTK_WORLD_TIME", text) && say(CONSOLE_DONE, "%02d:%02d until \"time game\"", hour, minute);
}

static const CfgMeta *setting(const char *name, char key[96]) {
    const CfgMeta *row = cfg_meta(name);
    if (row) snprintf(key, 96, "TOTK_%s", row->key);
    else say(CONSOLE_WRONG, "There is no setting called %s.", name);
    return row;
}

static int do_get(const char *rest) {
    char key[96];
    if (!*rest || strchr(rest, ' ')) return usage("get");
    const CfgMeta *row = setting(rest, key);
    if (!row) return 0;
    const char *value = cfg_value(key);
    return say(CONSOLE_SAID, "%s = %s   (%s%s%s)", rest, value && *value ? value : "(empty)", row->values ? row->values : "any text",
               row->def && *row->def ? ", default " : "", row->def ? row->def : "");
}

static int allows(const char *values, const char *value) {   // cfg.h CfgMeta.values
    if (!values) return 1;
    const char *dots = strstr(values, "..");
    if (dots) {
        char *end;
        double n = strtod(value, &end);
        return end != value && !*end && n >= strtod(values, NULL) && n <= strtod(dots + 2, NULL);
    }
    size_t len = strlen(value);
    for (const char *p = values; p; p = strchr(p, '|'), p = p ? p + 1 : NULL)
        if (!strncmp(p, value, len) && (!p[len] || p[len] == '|')) return 1;
    return 0;
}

// The table lists the usual frame rates; the game takes any between its ends, as the menu's exact rate does.
static int exact_rate(const char *key, const char *value) {
    char *end;
    long n = strtol(value, &end, 10);
    return !strcmp(key, "TOTK_FPS_LIMIT") && end != value && !*end && n >= FRAME_LIMIT_LOW && n <= FRAME_LIMIT_HIGH;
}

static int do_set(const char *rest) {
    char name[96], key[96];
    int end = 0;
    if (sscanf(rest, "%95s %n", name, &end) != 1 || !rest[end]) return usage("set");
    const char *value = rest + end;
    const CfgMeta *row = setting(name, key);
    if (!row) return 0;
    if (!allows(row->values, value) && !exact_rate(key, value)) return say(CONSOLE_WRONG, "%s takes %s", name, row->values);
    return change(key, value) && say(CONSOLE_DONE, "%s = %s%s", name, value, row->live ? "" : "   from the next start");
}

static int do_bench(const char *rest) {
    int start = !strcmp(rest, "start");
    if (*rest && !start && strcmp(rest, "stop")) return usage("bench");
    if (*rest && start == bench_is_active()) return say(CONSOLE_WRONG, start ? "One is running already." : "None is running.");
    if (*rest) return bench_toggle(), say(CONSOLE_DONE, start ? "Started. Close the console: it is measured as well." : "Stopped.");
    return bench_is_active() ? say(CONSOLE_SAID, "%.0f of %.0f s", bench_elapsed_s(), bench_target_s()) : say(CONSOLE_SAID, "None is running.");
}

static int do_clear(const char *rest) {
    (void)rest;
    said = 0;
    return 1;
}

static int do_help(const char *rest);
static const Command commands[] = {
    {"help", "help [command]", "this list", do_help},
    {"pos", "pos", "where Link is, in the minimap's numbers", do_pos},
    {"tp", "tp <east> <north> <height> | tp <saved place> | tp places | tp back", "take Link somewhere", do_tp},
    {"give", "give rupees <n> | give <item> [n]", "rupees, or something from the spawn list in front of Link", do_give},
    {"spawn", "spawn <actor> [count=<n>] [distance=<m>] ... | spawn remove", "the input script's SPAWN line", do_spawn},
    {"time", "time [<hour>[:<minute>] | game]", "the time of day", do_time},
    {"get", "get <setting>", "a setting of totk.ini and what it takes", do_get},
    {"set", "set <setting> <value>", "change one, as the menu does", do_set},
    {"bench", "bench [start | stop]", "the 60 s benchmark", do_bench},
    {"clear", "clear", "empty this window", do_clear},
};
enum { COMMANDS = sizeof commands / sizeof *commands };

static const Command *command_named(const char *name) {
    for (int i = 0; i < COMMANDS; i++)
        if (!strcmp(commands[i].name, name)) return &commands[i];
    return NULL;
}

static int do_help(const char *rest) {
    const Command *one = *rest ? command_named(rest) : NULL;
    if (one) return say(CONSOLE_SAID, "%s   %s", one->usage, one->about);
    if (*rest) return say(CONSOLE_WRONG, "There is no command called %s.", rest);
    for (int i = 0; i < COMMANDS; i++) say(CONSOLE_SAID, "%-6s %s", commands[i].name, commands[i].about);
    return 1;
}

int dev_console_run(const char *line) {
    char text[CONSOLE_LINE], *rest;
    line += strspn(line, " ");
    snprintf(text, sizeof text, "%s", line);
    for (size_t n = strlen(text); n && text[n - 1] == ' ';) text[--n] = 0;
    if (!*text) return 1;
    const char *last = dev_console_before(1);
    if (!last || strcmp(last, text)) memcpy(typed[asked++ % CONSOLE_HISTORY], text, sizeof text);
    say(CONSOLE_SAID, "> %.*s", CONSOLE_LINE - 3, text);
    rest = text + strcspn(text, " ");
    if (*rest) *rest++ = 0;
    rest += strspn(rest, " ");
    const Command *c = command_named(text);
    return c ? c->run(rest) : say(CONSOLE_WRONG, "There is no command called %s. \"help\" lists them.", text);
}

int dev_console_complete(const char *start, char *out, int cap) {
    const Command *one = NULL;
    for (int i = 0; i < COMMANDS; i++) {
        if (strncmp(commands[i].name, start, strlen(start))) continue;
        if (one) return 0;
        one = &commands[i];
    }
    if (one) snprintf(out, (size_t)cap, "%s ", one->name);
    return one != NULL;
}
