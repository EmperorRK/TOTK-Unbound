// Self-hostable co-op discovery, RFC 5389 STUN, and blind TCP relay broker (coop_broker.h).
#include "coop_broker.h"

#include "coop_crypto.h"
#include "coop_discovery.h"
#include "coop_net.h"
#include "coop_roomcode.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    BROKER_MAX_ROOMS   = 512,
    BROKER_MAX_CONNS   = 256,
    BROKER_MAX_SPLICES = 256,
    BROKER_MAX_PER_IP  = 8,
    BROKER_KX_S        = 5,
    BROKER_IDLE_S      = 65,
    BROKER_TOKEN_S     = 20,
    BROKER_SPLICE_BUF  = 32768,
    BROKER_CTRL_BUF    = 4096,
};

typedef enum { B_FREE, B_KX, B_AUTH, B_HOST, B_FOUND, B_RJOIN_WAIT } BStage;

typedef struct {
    BStage stage;
    coop_sock sock;
    CoopStream crypt;
    uint8_t srv_sk[32], srv_pk[32];
    char peer_ip[48];
    double created, last_rx;
    char in[BROKER_CTRL_BUF];
    size_t nin;
    char out[BROKER_CTRL_BUF];
    size_t oat, on;
    // Host registration data (valid when stage == B_HOST)
    char code[COOP_ROOM_CODE_CAP];
    int host_tcp_port, host_udp_port;
    uint64_t registration, wait_token;
    int close_after_send;
} BConn;

typedef struct {
    int active;
    coop_sock a, b;
    char ab[BROKER_SPLICE_BUF], ba[BROKER_SPLICE_BUF];
    size_t ab_at, ab_n, ba_at, ba_n;
    double last_io;
} BSplice;

static volatile int b_stopping;
void coop_broker_stop(void) { b_stopping = 1; }

static void conn_close(BConn *c) {
    if (coop_sock_ok(c->sock)) coop_sock_close(c->sock);
    coop_stream_reset(&c->crypt);
    coop_wipe(c->srv_sk, sizeof c->srv_sk);
    memset(c, 0, sizeof *c);
    c->sock = COOP_SOCK_BAD;
}

static void conn_queue_raw(BConn *c, const char *b, size_t n) {
    if (!n) return;
    if (c->oat) {
        memmove(c->out, c->out + c->oat, c->on - c->oat);
        c->on -= c->oat;
        c->oat = 0;
    }
    if (c->on + n > sizeof c->out) { c->close_after_send = 1; return; }
    memcpy(c->out + c->on, b, n);
    c->on += n;
}

static void conn_send_enc(BConn *c, const char *line) {
    char enc[1024];
    size_t n = coop_stream_seal(&c->crypt, line, strlen(line), enc, sizeof enc);
    if (n) conn_queue_raw(c, enc, n);
}

static int conn_flush(BConn *c) {
    if (c->oat == c->on) return 1;
    return coop_send_some(c->sock, c->out, c->on, &c->oat);
}

static int find_room_by_code(BConn *conns, int cap, const char *code) {
    for (int i = 0; i < cap; i++)
        if (conns[i].stage == B_HOST && !strcmp(conns[i].code, code)) return i;
    return -1;
}

static int count_rooms_total(BConn *conns, int cap) {
    int n = 0;
    for (int i = 0; i < cap; i++) n += conns[i].stage == B_HOST;
    return n;
}

static int count_rooms_ip(BConn *conns, int cap, const char *ip) {
    int n = 0;
    for (int i = 0; i < cap; i++) n += conns[i].stage == B_HOST && !strcmp(conns[i].peer_ip, ip);
    return n;
}

static int count_splices(BSplice *sp, int cap) {
    int n = 0;
    for (int i = 0; i < cap; i++) n += sp[i].active;
    return n;
}

static void splice_close(BSplice *s) {
    if (coop_sock_ok(s->a)) coop_sock_close(s->a);
    if (coop_sock_ok(s->b)) coop_sock_close(s->b);
    s->a = s->b = COOP_SOCK_BAD;
    s->active = 0;
}

static void splice_start(BSplice *splices, int cap, BConn *guest, BConn *host, double now) {
    // Send these before any game bytes, even when either socket is temporarily full.
    conn_send_enc(guest, "OK\n");
    conn_send_enc(host, "OK\n");
    int slot = -1;
    for (int i = 0; i < cap; i++)
        if (!splices[i].active) { slot = i; break; }
    if (slot < 0) { conn_close(guest); conn_close(host); return; }

    BSplice *sp = &splices[slot];
    memset(sp, 0, sizeof *sp);
    sp->active = 1;
    memcpy(sp->ba, guest->out + guest->oat, sp->ba_n = guest->on - guest->oat);
    memcpy(sp->ab, host->out + host->oat, sp->ab_n = host->on - host->oat);
    sp->a = guest->sock;
    sp->b = host->sock;
    sp->last_io = now;
    // Detach sockets from BConn without closing them, then wipe broker session keys.
    guest->sock = COOP_SOCK_BAD;
    host->sock = COOP_SOCK_BAD;
    conn_close(guest);
    conn_close(host);
}

static void splice_half(coop_sock src, coop_sock dst, char *buf, size_t *at, size_t *n, int can_read, int can_write, int *dead, double now, double *last_io) {
    if (can_read && !*n) {
        coop_ssize k = coop_recv(src, buf + *n, BROKER_SPLICE_BUF - *n);
        if (k == 0 || (k < 0 && !coop_would_block())) { *dead = 1; return; }
        if (k > 0) *n += (size_t)k, *last_io = now;
    }
    if ((can_write || *at < *n) && *at < *n) {
        size_t was = *at;
        if (!coop_send_some(dst, buf, *n, at)) { *dead = 1; return; }
        if (*at > was) *last_io = now;
        if (*at == *n) *at = *n = 0;
    }
}

static void handle_broker_cmd(const BrokerOptions *o, BConn *conns, int idx, BSplice *splices, const char *line, double now) {
    BConn *c = &conns[idx];
    static uint64_t serial;
    int port;
    char code[COOP_ROOM_CODE_CAP], requested[32], reply[128];
    const char *error = "ERR bad_request\n";
    if (c->stage == B_HOST && sscanf(line, "PING %d", &port) == 1 && port >= 0 && port <= 65535) {
        c->host_udp_port = port;
        c->last_rx = now;
        conn_send_enc(c, "PONG\n");
        return;
    }
    if (c->stage == B_AUTH && sscanf(line, "HOST %d %31s", &port, requested) == 2 && port > 0 && port <= 65535) {
        if (count_rooms_total(conns, BROKER_MAX_CONNS) >= o->max_rooms ||
            count_rooms_ip(conns, BROKER_MAX_CONNS, c->peer_ip) >= BROKER_MAX_PER_IP) {
            error = "ERR full\n";
            goto fail;
        }
        if (!coop_room_code_normalize(requested, code) || find_room_by_code(conns, BROKER_MAX_CONNS, code) >= 0) {
            int tries = 32;
            do {
                if (!tries-- || !coop_room_code_generate(code)) goto fail;
            } while (find_room_by_code(conns, BROKER_MAX_CONNS, code) >= 0);
        }
        c->stage = B_HOST;
        c->registration = ++serial;
        c->host_tcp_port = port;
        snprintf(c->code, sizeof c->code, "%s", code);
        snprintf(reply, sizeof reply, "CODE %s\n", code);
        conn_send_enc(c, reply);
        return;
    }
    if (c->stage == B_AUTH && sscanf(line, "JOIN %31s %d", requested, &port) == 2 && port >= 0 && port <= 65535 &&
        coop_room_code_normalize(requested, code)) {
        int i = find_room_by_code(conns, BROKER_MAX_CONNS, code);
        if (i < 0) { error = "ERR not_found\n"; goto fail; }
        BConn *host = &conns[i];
        // Use the TCP peer's observed address. Never accept arbitrary IPs in a punch request.
        if (port) {
            snprintf(reply, sizeof reply, "PUNCH %s %d\n", c->peer_ip, port);
            conn_send_enc(host, reply);
        }
        snprintf(reply, sizeof reply, "FOUND %s %d %d %d\n", host->peer_ip, host->host_tcp_port, host->host_udp_port, o->relay_enabled);
        conn_send_enc(c, reply);
        c->registration = host->registration;
        c->stage = B_FOUND;
        return;
    }
    if (o->relay_enabled && c->stage == B_FOUND && !strcmp(line, "RELAY")) {
        for (int i = 0; i < BROKER_MAX_CONNS; i++) {
            if (conns[i].stage != B_HOST || conns[i].registration != c->registration) continue;
            if (!coop_random_bytes(&c->wait_token, sizeof c->wait_token) || !c->wait_token) goto fail;
            c->stage = B_RJOIN_WAIT;
            c->last_rx = now;
            snprintf(reply, sizeof reply, "RELAY %016llx\n", (unsigned long long)c->wait_token);
            conn_send_enc(&conns[i], reply);
            return;
        }
    }
    unsigned long long token;
    if (o->relay_enabled && c->stage == B_AUTH && sscanf(line, "RHOST %llx", &token) == 1 && token) {
        for (int i = 0; i < BROKER_MAX_CONNS; i++) {
            BConn *g = &conns[i];
            if (g->stage == B_RJOIN_WAIT && !g->close_after_send && g->wait_token == token && now - g->last_rx < BROKER_TOKEN_S) {
                splice_start(splices, BROKER_MAX_SPLICES, g, c, now);
                return;
            }
        }
    }
fail:
    conn_send_enc(c, error);
    c->close_after_send = 1;
}

static void conn_read(const BrokerOptions *o, BConn *conns, int idx, BSplice *splices, double now) {
    BConn *c = &conns[idx];
    if (c->stage == B_KX) {
        coop_ssize k = coop_recv(c->sock, c->in + c->nin, sizeof c->in - 1 - c->nin);
        if (k < 0 && coop_would_block()) return;
        if (k <= 0) { conn_close(c); return; }
        c->nin += (size_t)k;
        char *nl = memchr(c->in, '\n', c->nin);
        if (!nl) { if (c->nin > 256) conn_close(c); return; }
        size_t len = (size_t)(nl - c->in), consumed = len + 1;
        if (len && c->in[len - 1] == '\r') len--;
        c->in[len] = 0;
        static const char pfx[] = "~bkx x25519:";
        uint8_t cli_pk[32], shared[32];
        if (strncmp(c->in, pfx, sizeof pfx - 1) || !coop_hex_decode(c->in + sizeof pfx - 1, cli_pk, 32) ||
            !coop_x25519(shared, c->srv_sk, cli_pk)) {
            conn_close(c);
            return;
        }
        coop_wipe(c->srv_sk, sizeof c->srv_sk);
        CoopSessionKeys keys;
        coop_derive_session_keys(&keys, shared, c->srv_pk, cli_pk, COOP_BROKER_TAG);
        coop_wipe(shared, sizeof shared);
        coop_stream_init(&c->crypt, keys.s2c_tcp, keys.c2s_tcp);
        coop_wipe(&keys, sizeof keys);
        c->stage = B_AUTH;
        c->last_rx = now;
        size_t rem = c->nin - consumed;
        char tail[BROKER_CTRL_BUF];
        if (rem) memcpy(tail, c->in + consumed, rem);
        c->nin = 0;
        if (rem) {
            size_t used = 0;
            if (!coop_stream_open(&c->crypt, tail, rem, &used, c->in, sizeof c->in - 1, &c->nin) || used != rem) {
                conn_close(c);
                return;
            }
        }
        if (!c->nin) return;
    } else {
        char raw[2048];
        coop_ssize k = coop_recv(c->sock, raw, sizeof raw);
        if (k < 0 && coop_would_block()) return;
        if (k <= 0) { conn_close(c); return; }
        size_t used = 0;
        if (!coop_stream_open(&c->crypt, raw, (size_t)k, &used, c->in, sizeof c->in - 1, &c->nin) || used != (size_t)k) {
            conn_close(c);
            return;
        }
    }
    c->in[c->nin] = 0;
    char *line = c->in, *nl;
    while (c->stage != B_FREE && (nl = strchr(line, '\n'))) {
        *nl = 0;
        size_t len = strlen(line);
        if (len && line[len - 1] == '\r') line[len - 1] = 0;
        handle_broker_cmd(o, conns, idx, splices, line, now);
        if (c->stage == B_FREE || c->close_after_send) return;
        line = nl + 1;
    }
    size_t rem = (size_t)(c->in + c->nin - line);
    memmove(c->in, line, rem);
    c->nin = rem;
}

int coop_broker_run(const BrokerOptions *o) {
    b_stopping = 0;
    int port = o->port > 0 ? o->port : COOP_BROKER_PORT;
    coop_sock tcp = coop_listen_tcp(port, o->local_only);
    if (!coop_sock_ok(tcp)) return 0;
    coop_sock udp = coop_listen_udp(port, o->local_only);
    if (!coop_sock_ok(udp) && o->log)
        o->log("broker: UDP port %d unavailable (STUN reflexive discovery disabled)", port);
    coop_sock status = o->status_port ? coop_listen_tcp(o->status_port, o->local_only) : COOP_SOCK_BAD;

    BConn *conns = calloc(BROKER_MAX_CONNS, sizeof *conns);
    BSplice *splices = calloc(BROKER_MAX_SPLICES, sizeof *splices);
    if (!conns || !splices) {
        free(conns); free(splices);
        coop_sock_close(tcp);
        if (coop_sock_ok(udp)) coop_sock_close(udp);
        if (coop_sock_ok(status)) coop_sock_close(status);
        return 0;
    }
    for (int i = 0; i < BROKER_MAX_CONNS; i++) conns[i].sock = COOP_SOCK_BAD;
    for (int i = 0; i < BROKER_MAX_SPLICES; i++) splices[i].a = splices[i].b = COOP_SOCK_BAD;
    long long started = (long long)time(NULL);
    int max_rooms = o->max_rooms > 0 && o->max_rooms <= BROKER_MAX_ROOMS ? o->max_rooms : 256;
    if (o->log) o->log("broker: listening on TCP+UDP port %d (max %d rooms, relay %s)", port, max_rooms, o->relay_enabled ? "on" : "off");

    CoopWait w[3 + BROKER_MAX_CONNS + 2 * BROKER_MAX_SPLICES];
    int at_conn[BROKER_MAX_CONNS], at_sa[BROKER_MAX_SPLICES], at_sb[BROKER_MAX_SPLICES];

    while (!b_stopping) {
        int n = 0;
        int at_tcp = n; w[n++] = coop_wait_for(tcp, 0);
        int at_udp = coop_sock_ok(udp) ? (w[n] = coop_wait_for(udp, 0), n++) : -1;
        int at_st = coop_sock_ok(status) ? (w[n] = coop_wait_for(status, 0), n++) : -1;
        for (int i = 0; i < BROKER_MAX_CONNS; i++)
            at_conn[i] = conns[i].stage != B_FREE ? (w[n] = coop_wait_for(conns[i].sock, conns[i].oat < conns[i].on), n++) : -1;
        for (int i = 0; i < BROKER_MAX_SPLICES; i++) {
            if (splices[i].active) {
                at_sa[i] = n; w[n++] = coop_wait_for(splices[i].a, splices[i].ba_at < splices[i].ba_n);
                if (splices[i].ab_n) w[at_sa[i]].events &= ~COOP_WAIT_IN;
                at_sb[i] = n; w[n++] = coop_wait_for(splices[i].b, splices[i].ab_at < splices[i].ab_n);
                if (splices[i].ba_n) w[at_sb[i]].events &= ~COOP_WAIT_IN;
            } else at_sa[i] = at_sb[i] = -1;
        }
        coop_wait(w, n, 20);
        double now = coop_mono_s();

        // UDP RFC 5389 STUN responder
        if (at_udp >= 0 && coop_can_read(&w[at_udp])) {
            for (int i = 0; i < 64; i++) {
                uint8_t pkt[512], resp[COOP_STUN_RESP_SIZE];
                struct sockaddr_in from;
                socklen_t fl = sizeof from;
                coop_ssize k = recvfrom(udp, (char *)pkt, sizeof pkt, 0, (struct sockaddr *)&from, &fl);
                if (k < 0 && coop_would_block()) break;
                if (k >= COOP_STUN_REQ_SIZE && coop_stun_is_request(pkt, (size_t)k)) {
                    size_t rn = coop_stun_build_response(pkt, &from, resp);
                    sendto(udp, (const char *)resp, (int)rn, 0, (const struct sockaddr *)&from, sizeof from);
                }
            }
        }

        // Optional status port (aggregate counts only — never reveals room codes or IPs)
        if (at_st >= 0 && coop_can_read(&w[at_st])) {
            coop_sock ss;
            while (coop_sock_ok(ss = accept(status, NULL, NULL))) {
                char msg[128];
                int mn = snprintf(msg, sizeof msg, "B\t1\t%d\t%d\t%d\t%d\t%lld\t%lld\n",
                                  count_rooms_total(conns, BROKER_MAX_CONNS), max_rooms,
                                  count_splices(splices, BROKER_MAX_SPLICES), o->relay_enabled ? 1 : 0,
                                  started, (long long)time(NULL));
                coop_send(ss, msg, (size_t)mn);
                coop_sock_close(ss);
            }
        }

        // Accept new broker TCP connections
        if (coop_can_read(&w[at_tcp])) {
            coop_sock ns;
            for (int j = 0; j < 16 && coop_sock_ok(ns = accept(tcp, NULL, NULL)); j++) {
                int slot = -1;
                for (int i = 0; i < BROKER_MAX_CONNS; i++)
                    if (conns[i].stage == B_FREE) { slot = i; break; }
                if (slot < 0) { coop_sock_close(ns); continue; }
                BConn *c = &conns[slot];
                if (!coop_x25519_keypair(c->srv_sk, c->srv_pk)) { coop_sock_close(ns); continue; }
                coop_sock_session(ns);
                c->stage = B_KX;
                c->sock = ns;
                c->created = c->last_rx = now;
                coop_peer_name(ns, c->peer_ip, sizeof c->peer_ip);
                char hex[65], greet[112];
                coop_hex_encode(c->srv_pk, 32, hex);
                int gn = snprintf(greet, sizeof greet, "B v1 e=x25519:%s\n", hex);
                conn_queue_raw(c, greet, (size_t)gn);
                conn_flush(c);
            }
        }

        // Step active broker control connections
        for (int i = 0; i < BROKER_MAX_CONNS; i++) {
            BConn *c = &conns[i];
            if (c->stage == B_FREE || at_conn[i] < 0) continue;
            if (!c->close_after_send && coop_can_read(&w[at_conn[i]])) conn_read(o, conns, i, splices, now);
            if (c->stage == B_FREE) continue;
            if (!conn_flush(c)) { conn_close(c); continue; }
            if (c->close_after_send && c->oat == c->on) { conn_close(c); continue; }
            double limit = (c->stage == B_KX || c->stage == B_AUTH || c->stage == B_FOUND) ? BROKER_KX_S : (c->stage == B_RJOIN_WAIT ? BROKER_TOKEN_S : BROKER_IDLE_S);
            if (now - c->last_rx > limit) conn_close(c);
        }

        // Step active blind relay splices
        for (int i = 0; i < BROKER_MAX_SPLICES; i++) {
            BSplice *sp = &splices[i];
            if (!sp->active || at_sa[i] < 0 || at_sb[i] < 0) continue;
            int dead = 0;
            splice_half(sp->a, sp->b, sp->ab, &sp->ab_at, &sp->ab_n, coop_can_read(&w[at_sa[i]]), coop_can_write(&w[at_sb[i]]), &dead, now, &sp->last_io);
            if (!dead)
                splice_half(sp->b, sp->a, sp->ba, &sp->ba_at, &sp->ba_n, coop_can_read(&w[at_sb[i]]), coop_can_write(&w[at_sa[i]]), &dead, now, &sp->last_io);
            if (dead || now - sp->last_io > BROKER_IDLE_S) splice_close(sp);
        }

    }

    for (int i = 0; i < BROKER_MAX_CONNS; i++)
        if (conns[i].stage != B_FREE) conn_close(&conns[i]);
    for (int i = 0; i < BROKER_MAX_SPLICES; i++)
        if (splices[i].active) splice_close(&splices[i]);
    free(conns); free(splices);
    coop_sock_close(tcp);
    if (coop_sock_ok(udp)) coop_sock_close(udp);
    if (coop_sock_ok(status)) coop_sock_close(status);
    return 1;
}
