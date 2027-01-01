// totk-coop-server: a co-op room of its own, for sessions in which nobody hosts. No game and no game files: the room is
// runtime/coop_relay.c, the world it keeps runtime/coop_world.c; this file reads the options and ends it in order.
#include "coop_net.h"
#include "coop_discovery.h"
#include "coop_broker.h"
#include "coop_difficulty.h"
#include "coop_relay.h"
#include <stdarg.h>

#ifndef _WIN32
#include <signal.h>
#endif

enum { PORT = 5578, PLAYERS = 4, PLAYERS_MOST = 8, MOST_DAMAGE = 1000000 };
static volatile int ended;   // the world is saved

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...) {
    char when[24], text[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    coop_stamp(when);
    printf("%.4s-%.2s-%.2s %.2s:%.2s:%.2s %s\n", when, when + 4, when + 6, when + 9, when + 11, when + 13, text);
    fflush(stdout);
}

#ifdef _WIN32
static BOOL WINAPI on_console(DWORD event) {   // Ctrl-C, Ctrl-Break, the console closing: Windows ends us when this returns
    (void)event;
    relay_stop(), coop_broker_stop();
    for (int i = 0; i < 80 && !ended; i++) Sleep(50);
    return TRUE;
}
#else
static void on_signal(int number) { (void)number, relay_stop(), coop_broker_stop(); }
#endif

// For the program that started us: a line "stop" on stdin, or its end, ends the server.
static int percent(const char *v) {   // -1: not one that a room can have
    char *end;
    long n = v && *v ? strtol(v, &end, 10) : 0;
    return v && *v && (*end || n < 0 || n > COOP_DIFFICULTY_MOST) ? -1 : (int)n;
}

static COOP_THREAD read_orders(void *unused) {
    (void)unused;
    char line[64];
    while (fgets(line, sizeof line, stdin) && strncmp(line, "stop", 4)) {}
    relay_stop(), coop_broker_stop();
    return 0;
}

int main(int argc, char **argv) {
    const char *port = getenv("TOTK_COOP_SERVER_PORT"), *status = NULL, *control = NULL, *players = getenv("TOTK_COOP_PLAYER_LIMIT");
    const char *state = getenv("STATE_DIRECTORY"), *password = getenv("TOTK_COOP_PASSWORD"), *mods = getenv("TOTK_COOP_MODS_HASH");
    const char *broker = getenv("TOTK_COOP_BROKER"), *code = getenv("TOTK_COOP_ROOM_CODE");
    const char *health = getenv("TOTK_COOP_ENEMY_HEALTH"), *damage = getenv("TOTK_COOP_ENEMY_DAMAGE");
    int local_only = 0, orders = 0, service = 0, no_relay = 0;
    const struct { const char *name, **value; int *on; } option[] = {
        {"--broker-server", 0, &service}, {"--no-relay", 0, &no_relay}, {"--broker", &broker, 0}, {"--room-code", &code, 0},
        {"--port", &port, 0}, {"--players", &players, 0}, {"--enemy-health", &health, 0}, {"--enemy-damage", &damage, 0}, {"--status-port", &status, 0}, {"--control-port", &control, 0}, {"--state-dir", &state, 0},
        {"--password", &password, 0}, {"--mods-hash", &mods, 0}, {"--local-only", 0, &local_only}, {"--stdin-control", 0, &orders}};
    enum { OPTIONS = sizeof option / sizeof *option };
    for (int i = 1; i < argc; i++) {
        int k = 0;
        if (!strcmp(argv[i], "--version")) { printf("totk-coop-server co-op version %d\n", COOP_PROTO); return 0; }
        while (k < OPTIONS && strcmp(argv[i], option[k].name)) k++;
        if (k < OPTIONS && option[k].on) *option[k].on = 1;
        else if (k < OPTIONS && i + 1 < argc) *option[k].value = argv[++i];
        else {
            fprintf(stderr, "usage: totk-coop-server [--port N] [--players 2-8] [--status-port N] [--control-port N] [--state-dir DIR] [--password PW]\n"
                            "                        [--mods-hash HEX|any] [--local-only] [--stdin-control] [--version]\n"
                            "                        [--enemy-health 0-200] [--enemy-damage 0-200]\n"
                            "                        [--broker HOST[:PORT] [--room-code CODE] | --broker-server [--no-relay]]\n");
            return 2;
        }
    }
    int p = port && *port ? atoi(port) : service ? COOP_BROKER_PORT : PORT;
    char host[128], norm[COOP_ROOM_CODE_CAP];
    int broker_port;
    if ((broker && *broker && (local_only || service || !coop_parse_host_port(broker, host, sizeof host, &broker_port, COOP_BROKER_PORT))) ||
        (code && *code && (!broker || !*broker || !coop_room_code_normalize(code, norm))) || (no_relay && !service)) {
        fprintf(stderr, "Check --broker and --room-code. Local-only rooms cannot publish codes. --no-relay requires --broker-server.\n");
        return 2;
    }
    int s = local_only ? 0 : status ? atoi(status) : service ? 0 : p + 1;
    int c = local_only ? 0 : control ? atoi(control) : s ? s + 1 : 0;
    if (p < 1 || p > 65535 || s < 0 || s > 65535 || c < 0 || c > 65535) { fprintf(stderr, "a port is a number from 1 to 65535\n"); return 2; }

    int most = players && *players ? atoi(players) : PLAYERS;
    if (most < 2 || most > PLAYERS_MOST) { fprintf(stderr, "--players is a number from 2 to %d\n", PLAYERS_MOST); return 2; }

    int more_health = percent(health), more_damage = percent(damage);
    if (more_health < 0 || more_damage < 0) { fprintf(stderr, "--enemy-health and --enemy-damage are percent, from 0 to %d\n", COOP_DIFFICULTY_MOST); return 2; }
    // Companion supplies both from the same profile. The public status line must stay a single bounded record.
    const char *list = getenv("TOTK_COOP_MOD_LIST");
    const char *base64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=";
    if (list && (!*list || strlen(list) > 30000 || list[strspn(list, base64)]
                 || !mods || strlen(mods) != 8 || strspn(mods, "0123456789abcdef") != 8 || !s || service)) {
        fprintf(stderr, "Expected a co-op mod list with a matching mods hash and a status port.\n");
        return 2;
    }

    char folder[480] = "", areas[512];
#ifdef _WIN32
    SetConsoleCtrlHandler(on_console, TRUE);
    if (state) snprintf(folder, sizeof folder, "%s", state);
#else
    signal(SIGPIPE, SIG_IGN), signal(SIGTERM, on_signal), signal(SIGINT, on_signal);
    if (state) snprintf(folder, sizeof folder, "%.*s", (int)strcspn(state, ":"), state);   // systemd may name several
#endif
    snprintf(areas, sizeof areas, "%s/solo-areas.txt", folder);
    if (orders && !coop_thread_start(read_orders, NULL)) { say("coop server: no thread for stdin"); return 1; }
    if (service) {
        int ok = coop_broker_run(&(BrokerOptions){.port = p, .local_only = local_only, .status_port = s,
                                                 .max_rooms = 128, .relay_enabled = !no_relay, .log = say});
        if (!ok) say("broker: cannot listen on port %d", p);
        ended = 1;
        _Exit(!ok);
    }
    say("coop server: co-op version %d, port %d, up to %d players; password %s, mods %s", COOP_PROTO, p, most, password && *password ? "set" : "none",
        mods && *mods ? mods : "as the first player's");
    if (!*folder) say("coop server: no --state-dir: the world ends with the server");
    int ok = relay_run(&(RelayOptions){.hooks = {.log = say}, .port = p, .local_only = local_only, .first_id = 1, .players = most,
                                       .broker = broker, .room_code = code, .most_damage = MOST_DAMAGE, .enemy_health = more_health, .enemy_damage = more_damage, .password = password, .mods = mods, .areas = *folder ? areas : NULL,
                                       .state_dir = *folder ? folder : NULL, .status_port = s, .control_port = c, .mod_list = list});
    say(ok ? "coop server: stopped" : "coop server: cannot listen on port %d", p);
    ended = 1;
    fflush(stdout);
    _Exit(!ok);   // not exit: the thread that reads stdin may hold its lock
}
