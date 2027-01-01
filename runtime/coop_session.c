// The session. A hosting game runs the room itself (coop_relay.c) and is player 0; a joining game has one connection, to a hosting
// game or a server, and gets its number from there. Either way what this game has to say is collected by the parts of the co-op,
// put together here sixty times a second (own_lines) and sent; and what comes from the others is handed to the part it is for
// (coop_line, coop.c), on this thread. The lines: docs/online-protocol.md.
//
// One game leads the clock, the weather and the Blood Moons: the hosting one, or on a server the player the "c" line names.
#include "coop_session.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "coop_crypto.h"
#include "coop_discovery.h"
#include "coop_fast.h"
#include "coop_net.h"
#include "coop_outq.h"

#include "cfg.h"
#include "coop_actors.h"
#include "coop_breaks.h"
#include "coop_chat.h"
#include "coop_clock.h"
#include "coop_difficulty.h"
#include "coop_foes.h"
#include "coop_game.h"
#include "coop_link.h"
#include "coop_moves.h"
#include "coop_places.h"
#include "coop_player.h"
#include "coop_relay.h"
#include "coop_target.h"
#include "coop_travelers.h"
#include "coop_weather.h"
#include "host.h"
#include "modules.h"
#include "mods.h"

enum { SEND_MS = 16, SILENT_MS = 15000, RULES_MS = 500, AGAIN_MS = 1000, HANDOVER_MS = 10000, LINES = 1 << 17,
       COOP_WIRE_CAP = COOP_OUTQ_TAKE + ((COOP_OUTQ_TAKE / COOP_CRYPT_CHUNK) + 2) * (COOP_CRYPT_HDR + COOP_CRYPT_TAG) };

static int role;                               // coop_role
static volatile int listening;                 // hosting: the room is open
static volatile int joined, number = -1;       // joining: connected; the number it was given, -1 not yet
static volatile int leader = -1, count;        // the "c" line's: who leads, how many play
static volatile int trying;                    // no connection yet
static const char *volatile refused;           // for the menu: why the room does not want this game; it does not ask again
// Who opens the next room if the host is gone ("~host"), and what of this one goes on in it. See join().
static struct { int id, port; char address[64]; } heir = {.id = -1};
static struct { int number, players, moons, rests; } last = {.number = -1};

int coop_role(void) { return role; }
int coop_self(void) { return role == 1 ? 0 : role == 2 && joined ? number : -1; }
static int leads(void) { return role == 1 || (coop_self() > 0 && leader == number); }
int coop_world_role(void) { return leads() ? 1 : role == 2 && joined ? 2 : 0; }
const char *coop_join_error(void) { return refused; }
void coop_refuse(const char *why) { refused = why; }
int coop_retrying(void) { return trying; }
int coop_net_state(int *players) {
    *players = 0;
    if (!role) return COOP_NET_NONE;
    if (role == 1) {
        if (!listening) return COOP_NET_CONNECTING;
        *players = relay_players();
        return COOP_NET_ONLINE;
    }
    if (refused || !joined) return COOP_NET_OFFLINE;
    if (number < 0) return COOP_NET_CONNECTING;
    *players = count;
    return COOP_NET_ONLINE;
}

// ---- the mods: a room takes only games with its own set

static uint32_t mix(uint32_t h, uint32_t v) { return (h ^ v) * 16777619u; }
static const ModInfo *mod_in_use(int i) {
    const ModInfo *m = mods_at(i);
    return m && m->enabled && m->problem == MOD_OK ? m : NULL;
}
void coop_mods_hash_str(char out[16]) {   // of their names in order, but for texture packs, which only their own player sees; every version of the co-op has the same
    uint32_t h = 2166136261u;
    int any = 0;
    for (int i = 0; i < mods_count(); i++) {
        const ModInfo *m = mod_in_use(i);
        if (!m || m->textures_only) continue;
        if (any++) h = mix(h, '|');
        for (const char *p = m->name; *p; p++) h = mix(h, (unsigned char)*p);
    }
    snprintf(out, 16, "%08x", any ? h : 0u);
}
// A room is for one version of the game: things have other names and numbers in the other. It is told with the mods, which every
// release of the co-op compares; 1.4.3, the first that had it, says nothing.
#define ON_121 "-121"
static void room_id(char out[16]) {
    coop_mods_hash_str(out);
    if (!RT_V143) strcat(out, ON_121);
}
uint32_t coop_patch_signature(void) {   // of what they change in the game; only told, not asked for
    uint32_t h = 2166136261u;
    for (int i = 0; i < mods_count(); i++) {
        const ModInfo *m = mod_in_use(i);
        if (!m) continue;
        for (int k = 0; k < m->nplugins && k < MOD_CODE_SETS; k++) h = mix(h, m->plugin_contents[k]);
        for (int k = 0; k < m->nsets && k < MOD_CODE_SETS; k++) h = mix(h, m->sets[k]);
        for (int k = 0; k < m->ndata && k < 16; k++) h = mix(h, m->data[k]);
    }
    return h;
}

// ---- what this game says

static int this_pc_only(void) {
    const char *v = cfg_get("TOTK_COOP_LOCAL_ONLY");
    return v && !strcmp(v, "1");
}
static size_t own_lines(char *out, size_t cap, int id) {
    size_t n = coop_player_lines(out, cap, id);
    n += coop_places_say(out + n, cap - n, id);
    n += coop_foes_lines(out + n, cap - n);
    n += coop_thrown_lines(out + n, cap - n);
    n += coop_say_take(out + n, cap - n);
    n += coop_progress_lines(out + n, cap - n);
    return n + coop_chat_take(out + n, cap - n, id);
}
static size_t world_lines(char *out, size_t cap, int all) {   // the leading game's, once a second: what changed, or everything
    size_t n = coop_clock_say(out, cap);
    n += coop_weather_lines(out + n, cap - n, all);
    return n + coop_travelers_lines(out + n, cap - n, all);
}
static size_t told_once(char *out, size_t cap, int *beaten, int *broken, int ours) {   // what lasts, in as many parts as it takes; -1: all said
    size_t n = *beaten >= 0 ? coop_beaten_list(out, cap, beaten, ours) : 0;
    return n + (*broken >= 0 && *beaten < 0 ? coop_breaks_list(out + n, cap - n, broken, ours) : 0);
}

// ---- hosting

static volatile int newcomer[COOP_PLAYERS];

// The rules of the room this game hosts are its settings, also when they change. One that took over goes on with the rules of the
// room before, until its player changes a setting.
static void rules_look(int start, int took_over) {
    static int health, damage;
    int h = coop_percent_more("TOTK_COOP_ENEMY_HEALTH"), d = coop_percent_more("TOTK_COOP_ENEMY_DAMAGE");
    int changed = h != health || d != damage;
    health = h, damage = d;
    if (start ? !took_over : changed) coop_difficulty_rules(h, d), relay_rules(h, d);
}
static void came(int id) {
    coop_link_start(id);
    coop_difficulty_players(relay_players());
    __atomic_store_n(&newcomer[id], 1, __ATOMIC_RELEASE);
    coop_player_connected(), coop_progress_connected();
}
static void went(int id, int remaining) {
    coop_difficulty_players(remaining + 1);
    coop_forget(id), coop_places_left(id);
    if (!remaining) coop_target_off();
}
static void guest_said(int id, char *line, size_t len) {
    (void)len;
    uint64_t since = plat_now_ms();
    if (*line == '=') coop_link_reply(id, line);
    else if (*line != 'C' && *line != 'K') coop_line(line);   // the clock and the weather are this game's
    coop_link_held(since);
}
static void room_log(const char *fmt, ...) {
    char s[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s, sizeof s, fmt, ap);
    va_end(ap);
    rt_log("%s", s);
}
static void welcome(int id, char *buf, size_t cap) {
    int beaten = 0, broken = 0;
    relay_to(id, buf, coop_weather_lines(buf, cap, 1));
    while (beaten >= 0 || broken >= 0) relay_to(id, buf, told_once(buf, cap, &beaten, &broken, 0));
}
static void send_loop(void *arg) {
    (void)arg;
    static char buf[LINES];
    uint64_t second = 0, rules = 0;
    plat_thread_priority(PLAT_PRIO_ABOVE_NORMAL);
    for (;;) {
        uint64_t since = plat_now_ms();
        if (since - rules >= RULES_MS) rules = since, rules_look(0, 0);
        if (!relay_count()) { plat_sleep_ms(COOP_SEND_MS); continue; }
        for (int id = 1; id < COOP_PLAYERS; id++)
            if (relay_live(id) && __atomic_exchange_n(&newcomer[id], 0, __ATOMIC_ACQ_REL)) welcome(id, buf, sizeof buf - 1);
        if (since - second >= 1000) {
            second = since;
            coop_link_second();
            relay_broadcast(buf, world_lines(buf, sizeof buf - 1, 0), -1);
            for (int id = 1; id < COOP_PLAYERS; id++)
                if (relay_live(id)) relay_to(id, buf, (size_t)coop_link_probe(id, buf));
        }
        relay_say(buf, own_lines(buf, sizeof buf - 1, 0));
        coop_link_held(since);
        uint64_t took = plat_now_ms() - since;
        if (took < SEND_MS) plat_sleep_ms((uint32_t)(SEND_MS - took));
    }
}
static void turn_away(const char *why, const char *more);
static void host(int port, const char *own_mods, int players, int moons, int rests) {   // until the game ends; players: of the room it takes over, 0 none
    const char *mods = cfg_get("TOTK_COOP_MODS_HASH"), *areas = cfg_get("TOTK_COOP_SOLO_FILE"),
               *password = cfg_get("TOTK_COOP_PASSWORD");
    const char *broker = cfg_get("TOTK_COOP_BROKER"), *code = cfg_get("TOTK_COOP_ROOM_CODE");
    if (broker && *broker && this_pc_only()) {
        turn_away("Turn off local-only hosting to publish a room code.", "");
        return;
    }
    if (code && *code && (!broker || !*broker || !coop_looks_like_room_code(code))) {
        turn_away("Enter a broker address and a valid code, or clear the room code.", "");
        return;
    }
    int enemy_health, enemy_damage;
    rules_look(1, players > 0);
    coop_difficulty_now(&enemy_health, &enemy_damage);
    if (!plat_thread_spawn(send_loop, NULL, "coop send", 0)) { rt_log("session: no thread to send from"); return; }
    if (!mods || !*mods) mods = own_mods;
    int most = coop_player_limit(), guests = (most > players ? most : players) - 1;
    rt_log("session: hosting on port %d, up to %d guests, mods %s, %s password", port, guests, mods, password && *password ? "with a" : "no");
    listening = 1;
    relay_run(&(RelayOptions){.hooks = {.log = room_log, .joined = came, .left = went, .line = guest_said}, .port = port,
                              .broker = broker, .room_code = code, .local_only = this_pc_only(), .first_id = 1, .players = guests, .hosted = 1,
                              .initial_moons = moons, .initial_rests = rests,
                              .enemy_health = enemy_health, .enemy_damage = enemy_damage,
                              .most_damage = COOP_LIFE_MOST, .password = password, .mods = mods, .areas = areas && *areas ? areas : "coop-solo-areas.txt"});
    listening = 0;
    rt_log("session: cannot listen on port %d", port);
}

// ---- joined

static PlatMutex lock = PLAT_MUTEX_INIT;   // flow
static CoopFlow flow;
static struct {
    coop_sock fd;
    CoopOutq wait;
    CoopStream crypt;
    uint8_t srv_pk[32], cli_pk[32], udp_tx[32], udp_rx[32];
    char plain[COOP_OUTQ_TAKE];
    char part[COOP_WIRE_CAP];
    size_t at, n;
    char mods[16];
    int pending, protected_room;
    uint8_t expected[16];
    CoopDiscJoined discovery;
} up;   // part: sealed (or pre-KX) bytes taken out of wait, being sent
static struct { coop_sock fd; CoopFast way; } fast = {.fd = COOP_SOCK_BAD};   // poses and voice, while datagrams come through
static int whole_weather;   // it leads, and somebody came
static int beaten, broken;  // how much of what lasts this room was told (told_once)
static uint64_t second;     // when the last whole second of saying was

int coop_session_flow(CoopFlow *out) {
    if (!joined) return 0;
    plat_mutex_lock(&lock);
    *out = flow;
    plat_mutex_unlock(&lock);
    return 1;
}
static int queue(const char *s, size_t n) {
    if (!n || coop_outq_put(&up.wait, s, n)) return 1;
    rt_log("session: %zu KB wait for this slow connection; joining again to catch up", coop_outq_waiting(&up.wait) / 1024);
    return 0;
}
static int say_lines(const char *s, size_t n) {   // each its way
    double now = coop_mono_s();
    const char *slow = s, *end = s + n;
    if (coop_fast_up(&fast.way, now))
        for (const char *l = s, *nl; l < end && (nl = memchr(l, '\n', (size_t)(end - l))); l = nl + 1) {
            if (!coop_fast_send(&fast.way, fast.fd, l, (size_t)(nl + 1 - l), now)) continue;
            if (!queue(slow, (size_t)(l - slow))) return 0;
            slow = nl + 1;
        }
    return queue(slow, (size_t)(end - slow));
}
static int push(void) {   // as much as the connection takes now
    size_t sent = 0;
    int ok;
    do {
        if (up.at == up.n) {
            size_t pn = coop_outq_take(&up.wait, up.plain);
            up.at = 0;
            if (!pn) up.n = 0;
            else if (up.crypt.active) {
                up.n = coop_stream_seal(&up.crypt, up.plain, pn, up.part, sizeof up.part);
                if (!up.n) return 0;
            } else {
                memcpy(up.part, up.plain, pn);
                up.n = pn;
            }
        }
        size_t was = up.at;
        ok = coop_send_some(up.fd, up.part, up.n, &up.at);
        sent += up.at - was;
    } while (ok && up.n && up.at == up.n);
    plat_mutex_lock(&lock);
    flow.sent += sent + fast.way.sent, fast.way.sent = 0;
    flow.received += fast.way.received, fast.way.received = 0;
    flow.fast = coop_fast_up(&fast.way, coop_mono_s()), flow.lost = fast.way.lost_percent;
    flow.waiting = (unsigned)(coop_outq_waiting(&up.wait) + up.n - up.at);
    flow.replaced = up.wait.replaced, flow.voice = up.wait.voice;
    plat_mutex_unlock(&lock);
    return ok;
}

static void turn_away(const char *why, const char *more) {
    rt_log("session: not joined: %s%s", why, more);
    refused = why;
}
#define VERSIONS "Co-op versions differ. Update the game and server to matching builds."
#define OLD_UNENCRYPTED "This server uses an older unencrypted co-op version. Update the game and server to matching builds."
static size_t introduction(char *out, size_t cap, const char *mods, int id) {
    uint8_t pw_key[32];
    up.pending = id;
    up.protected_room = coop_password_key(cfg_get("TOTK_COOP_PASSWORD"), pw_key);
    if (up.protected_room) {
        coop_password_proof(pw_key, up.srv_pk, up.cli_pk, (uint8_t)(128 + id), up.expected);
        uint8_t proof[COOP_PW_PROOF_BYTES];
        char hex[COOP_PW_PROOF_BYTES * 2 + 1];
        coop_password_proof(pw_key, up.srv_pk, up.cli_pk, (uint8_t)id, proof);
        coop_hex_encode(proof, COOP_PW_PROOF_BYTES, hex);
        coop_wipe(pw_key, sizeof pw_key);
        coop_wipe(proof, sizeof proof);
        return (size_t)snprintf(out, cap, COOP_PROTO_LINE "%d m=%s p=%s\n", COOP_PROTO, mods, hex);
    }
    return (size_t)snprintf(out, cap, COOP_PROTO_LINE "%d m=%s p=0\n", COOP_PROTO, mods);
}
static int complete_client_kx(const char *line, const char *tail, size_t tail_len, char *buf, size_t cap, size_t *have) {
    int id = -1, v = -1;
    char more[80] = "";
    if (*line == 'X') {
        snprintf(more, sizeof more, " (%.70s)", line + 1);
        if (!strncmp(line, "X version", 9)) turn_away(VERSIONS, more);
        else rt_log("session: the room is full");
        return 0;
    }
    if (*line != 'I' || sscanf(line, "I %d %*s v%d", &id, &v) != 2) return 0;
    const char *e = strstr(line, " e=x25519:");
    if (v != COOP_PROTO || !e || !coop_hex_decode(e + 10, up.srv_pk, 32)) {
        snprintf(more, sizeof more, " (the room v%d, this game v%d)", v, COOP_PROTO);
        turn_away(v > 0 && v < COOP_PROTO ? OLD_UNENCRYPTED : VERSIONS, more);
        return 0;
    }
    if (id <= 0 || id >= COOP_PLAYERS) return 0;
    uint8_t cli_sk[32], shared[32];
    if (!coop_x25519_keypair(cli_sk, up.cli_pk) || !coop_x25519(shared, cli_sk, up.srv_pk)) {
        coop_wipe(cli_sk, sizeof cli_sk);
        coop_wipe(shared, sizeof shared);
        return 0;
    }
    coop_wipe(cli_sk, sizeof cli_sk);
    CoopSessionKeys keys;
    coop_derive_session_keys(&keys, shared, up.srv_pk, up.cli_pk, (uint8_t)id);
    coop_wipe(shared, sizeof shared);

    // Send cleartext "~kx x25519:<pub>\n" first via up.part, then activate encryption for "~proto ..." and all following lines.
    char pk_hex[65];
    coop_hex_encode(up.cli_pk, 32, pk_hex);
    up.at = 0;
    up.n = (size_t)snprintf(up.part, sizeof up.part, COOP_KX_LINE "x25519:%s\n", pk_hex);
    coop_stream_init(&up.crypt, keys.c2s_tcp, keys.s2c_tcp);
    memcpy(up.udp_tx, keys.c2s_udp, 32);
    memcpy(up.udp_rx, keys.s2c_udp, 32);
    coop_wipe(&keys, sizeof keys);

    char intro[128];
    size_t in = introduction(intro, sizeof intro, up.mods, id);
    if (!queue(intro, in) || !push()) return 0;

    *have = 0;
    if (tail_len) {
        static char raw[1 << 16];
        memcpy(raw, tail, tail_len);
        size_t used = 0;
        if (!coop_stream_open(&up.crypt, raw, tail_len, &used, buf, cap - 1, have) || used != tail_len) {
            rt_log("session: encrypted frame check failed");
            return 0;
        }
    }
    buf[*have] = 0;
    return 1;
}
static void room_said(const char *line) {   // I, X, c and the world
    int id = -1, moons, rests, players;
    unsigned world;
    char more[80] = "";
    if (*line == 'X') {
        snprintf(more, sizeof more, " (%.70s)", line + 1);
        if (!strncmp(line, "X version", 9)) turn_away(VERSIONS, more);
        else if (!strncmp(line, "X password", 10)) turn_away("Room password rejected. Check the password and restart.", "");
        else if (!strncmp(line, "X mods", 6) && !strstr(line, ON_121) != RT_V143)
            turn_away("The room plays another game version. Everyone needs the same one: 1.2.1 or 1.4.3.", more);
        else if (!strncmp(line, "X mods", 6)) turn_away("Mods differ. Match the host's enabled mods and load order, then restart.", more);
        else rt_log("session: the room is full");
    } else if (*line == '~') {
        int bid, bport, health, damage;
        char baddr[64];
        if (sscanf(line, COOP_WORLD_LINE "%x", &world) == 1) coop_rewards_world(world);
        else if (sscanf(line, COOP_HOST_LINE "%d %63s %d", &bid, baddr, &bport) == 3 && bid > 0 && bid < COOP_PLAYERS && bport > 0 && bport <= 65535) {
            heir.id = bid, heir.port = bport;
            snprintf(heir.address, sizeof heir.address, "%s", baddr);
        } else if (sscanf(line, COOP_RULES_LINE "%d %d", &health, &damage) == 2) coop_difficulty_rules(health, damage);
    } else if (sscanf(line, "c %d %d %d %d", &id, &moons, &rests, &players) == 4) {
        int was = leader;
        count = players, leader = id, last.players = players, last.moons = moons, last.rests = rests;
        coop_difficulty_players(players);
        int now = leads();
        whole_weather |= now;   // said whenever somebody comes or goes
        if (id == was) return;
        if (now) coop_clock_lead(moons, rests);
        else coop_clock_follow();
        coop_weather_role(now);
        rt_log("session: %s leads the clock and the weather (player %d)", now ? "this game" : "another game", id);
    }
}
static void open_datagrams(const char *line) {   // "u <key>": the room takes them on its own port
    unsigned long long key;
    socklen_t n = sizeof fast.way.to;
    struct sockaddr_in room;
    if (fast.way.key || number < 1 || getenv("TOTK_COOP_TCP_ONLY") || sscanf(line, "u %llx", &key) != 1 || !key || getpeername(up.fd, (struct sockaddr *)&room, &n)) return;
    if (up.discovery.udp_peer.sin_port) room = up.discovery.udp_peer;
    else if (up.discovery.relayed) return;
    if (!coop_sock_ok(fast.fd) && !coop_sock_ok(fast.fd = coop_listen_udp(0, 0))) return;
    coop_fast_open(&fast.way, key, number, up.udp_tx, up.udp_rx, coop_mono_s());
    fast.way.to = room, fast.way.known = 1;
}
static void take(char *line) {
    char c = *line;
    if (number < 0 && c != 'X') {
        uint8_t proof[16];
        if (strncmp(line, "~ready ", 7) ||
            (up.protected_room ? !coop_hex_decode(line + 7, proof, 16) || !coop_ct_eq(proof, up.expected, 16)
                               : strcmp(line + 7, "0") != 0)) {
            turn_away("Could not verify the room password. Check the host and password.", "");
            return;
        }
        number = last.number = up.pending, heir.id = -1;
        rt_log("session: this game is player %d (encrypted)", number);
        coop_player_connected(), coop_progress_connected();
        return;
    }
    if (c == 'u') { open_datagrams(line); return; }
    if (c == 'I' || c == 'X' || c == 'c' || c == '~') room_said(line);
    else if ((c == 'P' || c == 'W') && atoi(line + 1) == number) return;   // its own from before it had this number
    else if (c == 'K' && leads()) return;
    else coop_line(line);
}

static int say(uint64_t now) {   // 0: the connection will not do any more
    static char buf[LINES];
    if (number > 0) {
        size_t n = told_once(buf, sizeof buf / 2, &beaten, &broken, 1);
        n += own_lines(buf + n, sizeof buf - 1 - n, number);
        if (!say_lines(buf, n)) return 0;
        int all = whole_weather, due = now - second >= 1000;
        whole_weather = 0;
        if (leads() && (due || all) && !queue(buf, world_lines(buf, sizeof buf - 1, all))) return 0;
        if (due) {
            second = now;
            if (!queue(buf, (size_t)coop_link_probe(0, buf))) return 0;
            CoopTcp tcp = {0};
            coop_tcp_info(up.fd, &tcp);
            plat_mutex_lock(&lock);
            flow.tcp = tcp;
            plat_mutex_unlock(&lock);
            coop_link_second();
        }
    }
    int ok = push();
    coop_link_held(now);
    return ok;
}
static int hear(char *buf, size_t cap, size_t *have) {
    if (!up.crypt.active) {
        coop_ssize got = coop_recv(up.fd, buf + *have, cap - 1 - *have);
        if (got <= 0) return got < 0 && coop_would_block() ? 1 : 0;
        plat_mutex_lock(&lock);
        flow.received += (uint64_t)got;
        plat_mutex_unlock(&lock);
        buf[*have += (size_t)got] = 0;
        char *nl = memchr(buf, '\n', *have);
        if (!nl) return *have < 256;
        size_t len = (size_t)(nl - buf), consumed = len + 1;
        if (len && buf[len - 1] == '\r') len--;
        buf[len] = 0;
        if (!complete_client_kx(buf, buf + consumed, *have - consumed, buf, cap, have)) return 0;
        if (!*have) return !refused;
    } else {
        static char raw[16384];
        size_t space = cap - 1 - *have;
        if (space <= COOP_CRYPT_CHUNK) return 0;
        size_t want = space - COOP_CRYPT_CHUNK;
        if (want > sizeof raw) want = sizeof raw;
        coop_ssize got = coop_recv(up.fd, raw, want);
        if (got <= 0) return got < 0 && coop_would_block() ? 1 : 0;
        plat_mutex_lock(&lock);
        flow.received += (uint64_t)got;
        plat_mutex_unlock(&lock);
        size_t used = 0;
        if (!coop_stream_open(&up.crypt, raw, (size_t)got, &used, buf, cap - 1, have) || used != (size_t)got) {
            rt_log("session: encrypted frame check failed");
            return 0;
        }
        buf[*have] = 0;
    }
    char probe[COOP_PROBES][16];
    int n = number > 0 ? coop_take_probes(buf, have, probe) : 0, back = 0;   // before the lines that may wait for the game
    for (int i = 0; i < n; i++) {
        if (*probe[i] == '=') { coop_link_reply(0, probe[i]); continue; }
        *probe[i] = '=', probe[i][9] = '\n', back = 1;
        if (!queue(probe[i], 10)) return 0;
    }
    if (back && !push()) return 0;
    uint64_t since = plat_now_ms();
    char *s = buf, *end;
    for (; !refused && (end = strchr(s, '\n')); s = end + 1) *end = 0, take(s);
    coop_link_held(since);
    *have = (size_t)(buf + *have - s);
    memmove(buf, s, *have);
    if (*have == cap - 1) *have = 0;   // no line is that long
    return !refused;
}
static void hear_datagrams(void) {
    static char d[COOP_FAST_MOST + 1], line[COOP_FAST_LINE + 1];
    uint64_t since = plat_now_ms();
    for (int i = 0; i < 400 && coop_sock_ok(fast.fd); i++) {
        struct sockaddr_in from;
        socklen_t k = sizeof from;
        coop_ssize n = recvfrom(fast.fd, d, sizeof d, 0, (struct sockaddr *)&from, &k);
        if (n < 0 && coop_would_block()) break;
        int ours;
        if (n <= 0 || from.sin_addr.s_addr != fast.way.to.sin_addr.s_addr || !coop_fast_take(&fast.way, d, (size_t)n, coop_mono_s(), line, &ours)) continue;
        take(line);
    }
    static int was;
    int now = coop_fast_up(&fast.way, coop_mono_s());
    if (now != was) rt_log(now ? "session: movement and voice have their own way" : "session: movement and voice go with everything else");
    was = now;
    coop_link_held(since);
}
static int wait_for(int ms) {   // bit 0: something to read from the connection, bit 1: it takes more
    CoopWait w[2] = {coop_wait_for(up.fd, up.at < up.n)};
    int n = 1 + coop_sock_ok(fast.fd);
    if (n > 1) w[1] = coop_wait_for(fast.fd, 0);
    if (coop_wait(w, n, ms) <= 0) return 0;
    return coop_can_read(&w[0]) | coop_can_write(&w[0]) << 1;
}
static void talk(void) {   // until the connection ends
    static char buf[1 << 16];
    size_t have = 0;
    uint64_t next = 0, heard = plat_now_ms();
    for (;;) {
        uint64_t now = plat_now_ms();
        if (now - heard > SILENT_MS) return;
        if (now >= next) {
            if (!say(now)) return;
            next = now + SEND_MS;
            if (coop_sock_ok(fast.fd)) coop_fast_beat(&fast.way, fast.fd, coop_mono_s());
            now = plat_now_ms();
        }
        // It reads after every sending, also when that took longer than until the next: a slow game would else never hear anything.
        int ready = wait_for(now < next ? (int)(next - now) : 0);
        hear_datagrams();
        if (refused) return;
        if ((ready & 2) && !push()) return;
        if (!(ready & 1)) continue;
        if (!hear(buf, sizeof buf, &have)) return;
        heard = plat_now_ms();
    }
}
static void left(void) {
    int led = leads();
    if (coop_sock_ok(fast.fd)) coop_sock_close(fast.fd), fast.fd = COOP_SOCK_BAD;
    coop_wipe(&fast.way, sizeof fast.way);
    coop_stream_reset(&up.crypt);
    coop_wipe(up.expected, sizeof up.expected);
    coop_wipe(up.udp_tx, sizeof up.udp_tx);
    coop_wipe(up.udp_rx, sizeof up.udp_rx);
    joined = 0, number = leader = -1, count = 0;
    coop_difficulty_players(0);
    coop_chat_reset();
    coop_clock_follow();
    if (led) coop_weather_role(0);
    coop_weather_left(), coop_foes_left(), coop_moves_left(), coop_target_off();
}

// The host is gone, not only this game's connection to it, when another guest cannot reach it either. So the heir does not open
// a room for itself: it waits at the room's port and still tries the host. When another guest of the same room knocks there, it
// completes the v13 encrypted handshake and checks mods and password before becoming host; that guest tries again a second later
// and is let in. The others try the host and the heir in turn.
static coop_sock door = COOP_SOCK_BAD;
static void door_close(void) { if (coop_sock_ok(door)) coop_sock_close(door), door = COOP_SOCK_BAD; }
static int knocked(const char *mods, int ms) {   // waits so long at the door; 1: somebody of this room was there
    CoopWait w = coop_wait_for(door, 0);
    if (coop_wait(&w, 1, ms) <= 0) return 0;
    coop_sock s = accept(door, NULL, NULL);
    if (!coop_sock_ok(s)) return 0;
    coop_nonblocking(s);

    uint8_t srv_sk[32], srv_pk[32], cli_pk[32], shared[32];
    if (!coop_x25519_keypair(srv_sk, srv_pk)) { coop_sock_close(s); return 0; }
    char pk_hex[65], hello[112];
    coop_hex_encode(srv_pk, 32, pk_hex);
    size_t hlen = (size_t)snprintf(hello, sizeof hello, "I 1 - v%d e=x25519:%s\n", COOP_PROTO, pk_hex), hat = 0;
    if (!coop_send_some(s, hello, hlen, &hat) || hat != hlen) { coop_wipe(srv_sk, 32); coop_sock_close(s); return 0; }

    char raw[512], plain[512];
    size_t rhave = 0, phave = 0;
    int kx_done = 0, ok = 0;
    CoopStream st;
    coop_stream_reset(&st);
    uint64_t deadline = plat_now_ms() + 1200;
    while (plat_now_ms() < deadline) {
        int left_ms = (int)(deadline - plat_now_ms());
        if (left_ms <= 0 || !(coop_poll_rw(s, 0, left_ms) & 1)) break;
        coop_ssize k = coop_recv(s, raw + rhave, sizeof raw - 1 - rhave);
        if (k <= 0) { if (k < 0 && coop_would_block()) continue; break; }
        rhave += (size_t)k;
        if (!kx_done) {
            char *nl = memchr(raw, '\n', rhave);
            if (!nl) { if (rhave > 200) break; continue; }
            size_t len = (size_t)(nl - raw), consumed = len + 1;
            if (len && raw[len - 1] == '\r') len--;
            raw[len] = 0;
            static const char pfx[] = COOP_KX_LINE "x25519:";
            if (strncmp(raw, pfx, sizeof pfx - 1) || !coop_hex_decode(raw + sizeof pfx - 1, cli_pk, 32)) break;
            if (!coop_x25519(shared, srv_sk, cli_pk)) break;
            CoopSessionKeys keys;
            coop_derive_session_keys(&keys, shared, srv_pk, cli_pk, 1);
            coop_stream_init(&st, keys.s2c_tcp, keys.c2s_tcp);
            coop_wipe(&keys, sizeof keys);
            coop_wipe(shared, 32);
            kx_done = 1;
            size_t rem = rhave - consumed;
            memmove(raw, raw + consumed, rem);
            rhave = rem;
        }
        if (kx_done && rhave) {
            size_t used = 0;
            if (!coop_stream_open(&st, raw, rhave, &used, plain, sizeof plain - 1, &phave)) break;
            memmove(raw, raw + used, rhave - used);
            rhave -= used;
            plain[phave] = 0;
            char *nl = memchr(plain, '\n', phave);
            if (nl) {
                *nl = 0;
                char want[128];
                uint8_t pw_key[32];
                if (coop_password_key(cfg_get("TOTK_COOP_PASSWORD"), pw_key)) {
                    uint8_t proof[COOP_PW_PROOF_BYTES];
                    char hex[COOP_PW_PROOF_BYTES * 2 + 1];
                    coop_password_proof(pw_key, srv_pk, cli_pk, 1, proof);
                    coop_hex_encode(proof, COOP_PW_PROOF_BYTES, hex);
                    coop_wipe(pw_key, sizeof pw_key);
                    coop_wipe(proof, sizeof proof);
                    snprintf(want, sizeof want, COOP_PROTO_LINE "%d m=%s p=%s", COOP_PROTO, mods, hex);
                } else {
                    snprintf(want, sizeof want, COOP_PROTO_LINE "%d m=%s p=0", COOP_PROTO, mods);
                }
                ok = !strcmp(plain, want);
                break;
            }
        }
    }
    coop_wipe(srv_sk, sizeof srv_sk);
    coop_stream_reset(&st);
    coop_sock_close(s);
    return ok;
}
static int own_door(coop_sock s) {   // the host was on this computer: the connection is to this game's own door
    char here[64], there[64];
    struct sockaddr_in a = {0};
    socklen_t n = sizeof a;
    if (!coop_sock_ok(door) || getsockname(s, (struct sockaddr *)&a, &n) || !inet_ntop(AF_INET, &a.sin_addr, here, sizeof here)) return 0;
    coop_peer_name(s, there, sizeof there);
    return !strcmp(here, there);
}
static void take_the_room(const char *mods) {
    rt_log("session: the host is gone for others too: this game hosts now, on port %d", heir.port);
    door_close();
    role = 1, trying = 0;
    coop_clock_lead(last.moons, last.rests);
    coop_weather_role(1);
    coop_progress_promote();
    host(heir.port, mods, last.players, last.moons, last.rests);
}
static void join(const char *address, const char *mods) {
    char where[128], at[128];
    snprintf(where, sizeof where, "%s", address);
    char *colon = strrchr(where, ':');
    if (!colon) { rt_log("session: TOTK_COOP=join:<address>:<port>"); return; }
    *colon = 0;
    int port = atoi(colon + 1), told = 0, turn = 0, hopeless;
    uint64_t lost = 0;   // since when; 0: not connected yet, or connected
    const char *v = getenv("TOTK_COOP_NO_HANDOVER");   // for tests
    const char *broker = cfg_get("TOTK_COOP_BROKER");
    const char *code = cfg_get("TOTK_COOP_ROOM_CODE");
    int by_code = code && *code;
    if (by_code && (!broker || !*broker || !coop_looks_like_room_code(code))) {
        turn_away("Enter a room code like HYRULE-4829 and the host's broker address.", "");
        return;
    }
    int handover = !by_code && (!v || *v != '1');
    while (!refused) {
        int due = handover && lost && heir.id > 0 && plat_now_ms() - lost >= HANDOVER_MS, mine = due && heir.id == last.number;
        int other = due && !mine && turn++ % 2, to = other ? heir.port : port;
        snprintf(at, sizeof at, "%s", other ? heir.address : where);
        if (due && !told++) rt_log("session: still no host; %s on port %d", mine ? "waiting for the others" : "also trying the guest who hosts next,", heir.port);
        if (mine && !coop_sock_ok(door)) door = coop_listen_tcp(heir.port, this_pc_only());
        trying = 1;
        hopeless = 0;
        if (by_code) {
            if (!getenv("TOTK_COOP_TCP_ONLY")) fast.fd = coop_listen_udp(0, 0);
            CoopDiscResult result = coop_discover_join(broker, code, fast.fd, &up.discovery);
            up.fd = up.discovery.tcp_sock;
            if (result != COOP_DISC_OK) {
                if (coop_sock_ok(fast.fd)) coop_sock_close(fast.fd), fast.fd = COOP_SOCK_BAD;
                if (!lost && (result == COOP_DISC_NOT_FOUND || result == COOP_DISC_NO_BROKER)) {
                    trying = 0;
                    turn_away(result == COOP_DISC_NOT_FOUND ? "Room code not found. Check the code and broker." : "Check the broker address.", "");
                    return;
                }
                rt_log("session: cannot reach room through broker, retrying");
                plat_sleep_ms(3000);
                continue;
            }
            rt_log("session: connected by room code (%s)", up.discovery.relayed ? "relayed" : "direct");
        } else up.fd = coop_connect_tcp(at, to, &hopeless);
        if (hopeless && !lost) { trying = 0, rt_log("session: no such address: %s", at); return; }
        if (coop_sock_ok(up.fd) && to == heir.port && own_door(up.fd)) coop_sock_close(up.fd), up.fd = COOP_SOCK_BAD;
        if (!coop_sock_ok(up.fd)) {
            if (!coop_sock_ok(door)) plat_sleep_ms(AGAIN_MS);
            else if (knocked(mods, AGAIN_MS)) { take_the_room(mods); return; }
            continue;
        }
        if (!by_code && (!due || told < 3)) told += due, rt_log("session: connected to %s:%d, mods %s", at, to, mods);
        coop_sock_session(up.fd);
        plat_mutex_lock(&lock);
        flow = (CoopFlow){0};
        plat_mutex_unlock(&lock);
        coop_stream_reset(&up.crypt);
        up.at = up.n = 0, second = 0, beaten = broken = 0;
        snprintf(up.mods, sizeof up.mods, "%.15s", mods);
        if (!coop_outq_init(&up.wait)) { rt_log("session: no memory for the connection"); coop_sock_close(up.fd); return; }
        coop_link_start(0);
        joined = 1, trying = 0;
        talk();
        int was_in = number >= 0;
        left();
        coop_sock_close(up.fd);
        if (refused) return;
        if (was_in) {   // the door is of the room before; the heir's room, once it let this game in, is the one to come back to
            memcpy(where, at, sizeof where), port = to;
            lost = plat_now_ms(), told = turn = 0;
            door_close();
        }
        if (was_in || !lost) rt_log("session: the connection is lost; trying again");
        if (!coop_sock_ok(door)) plat_sleep_ms(AGAIN_MS);
        else if (knocked(mods, AGAIN_MS)) { take_the_room(mods); return; }
    }
}

static void run(void *arg) {
    (void)arg;
    const char *what = cfg_get("TOTK_COOP");
    char mods[16];
    while (coop_now() < 5) plat_sleep_ms(500);   // first a world to talk about
    room_id(mods);
    plat_thread_priority(PLAT_PRIO_ABOVE_NORMAL);
    if (!coop_net_init()) rt_log("session: no network");
    else if (role == 1) host(atoi(what + 5), mods, 0, 0, 0);
    else join(what + 5, mods);
}
void coop_session_start(int as) {
    role = as;
    if (!plat_thread_spawn(run, NULL, "coop net", 0)) rt_log("session: no thread for the connection");
}
