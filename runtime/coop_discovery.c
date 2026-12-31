// Room-code discovery, RFC 5389 STUN, UDP hole punching, and encrypted broker client (coop_discovery.h).
#include "coop_discovery.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    STUN_BINDING_REQ  = 0x0001,
    STUN_BINDING_RESP = 0x0101,
    STUN_MAGIC_COOKIE = 0x2112A442u,
    STUN_ATTR_MAPPED  = 0x0001,
    STUN_ATTR_XORMAPPED = 0x0020,
    BROKER_PING_S     = 20,
    BROKER_TIMEOUT_S  = 65,
    BROKER_RETRY_S    = 5,
    PUNCH_DURATION_S  = 2,
    DIRECT_TCP_MS     = 1500,
    BROKER_IO_MS      = 5000,
};

static uint16_t rd16_be(const uint8_t *p) { return (uint16_t)((uint16_t)p[0] << 8 | p[1]); }
static uint32_t rd32_be(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void wr16_be(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8), p[1] = (uint8_t)v; }
static void wr32_be(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24), p[1] = (uint8_t)(v >> 16), p[2] = (uint8_t)(v >> 8), p[3] = (uint8_t)v; }

int coop_parse_host_port(const char *spec, char *host, size_t host_cap, int *port, int default_port) {
    if (!spec || !*spec || !host || !host_cap || !port) return 0;
    while (*spec == ' ' || *spec == '\t') spec++;
    const char *end = spec + strlen(spec);
    while (end > spec && (end[-1] == ' ' || end[-1] == '\t')) end--;
    if (end <= spec) return 0;

    const char *colon = NULL;
    for (const char *p = end; p > spec; p--) {
        if (p[-1] == ':') { colon = p - 1; break; }
    }
    int pnum = default_port;
    const char *hend = end;
    if (colon && colon > spec) {
        char pbuf[16];
        size_t plen = (size_t)(end - (colon + 1));
        if (!plen || plen >= sizeof pbuf) return 0;
        memcpy(pbuf, colon + 1, plen);
        pbuf[plen] = 0;
        char *ep = NULL;
        long v = strtol(pbuf, &ep, 10);
        if (!ep || *ep || v < 1 || v > 65535) return 0;
        pnum = (int)v;
        hend = colon;
    }
    size_t hlen = (size_t)(hend - spec);
    if (!hlen || hlen >= host_cap) return 0;
    for (size_t i = 0; i < hlen; i++)
        if (!isalnum((unsigned char)spec[i]) && spec[i] != '.' && spec[i] != '-') return 0;
    memcpy(host, spec, hlen);
    host[hlen] = 0;
    *port = pnum;
    return 1;
}

static int resolve_ipv4(const char *host, int port, struct sockaddr_in *out) {
    struct addrinfo hint = {.ai_family = AF_INET, .ai_socktype = SOCK_DGRAM}, *res = NULL;
    char svc[12];
    snprintf(svc, sizeof svc, "%d", port);
    if (getaddrinfo(host, svc, &hint, &res) || !res) return 0;
    memcpy(out, res->ai_addr, sizeof *out);
    freeaddrinfo(res);
    return 1;
}

// ---- RFC 5389 STUN

void coop_stun_build_request(uint8_t out[COOP_STUN_REQ_SIZE], uint8_t txid[12]) {
    if (!coop_random_bytes(txid, 12)) {
        for (int i = 0; i < 12; i++) txid[i] = (uint8_t)(coop_random_id() & 0xff);
    }
    wr16_be(out + 0, STUN_BINDING_REQ);
    wr16_be(out + 2, 0);
    wr32_be(out + 4, STUN_MAGIC_COOKIE);
    memcpy(out + 8, txid, 12);
}

int coop_stun_is_request(const uint8_t *pkt, size_t len) {
    return len == COOP_STUN_REQ_SIZE && !rd16_be(pkt + 2) && rd16_be(pkt) == STUN_BINDING_REQ && rd32_be(pkt + 4) == STUN_MAGIC_COOKIE;
}

size_t coop_stun_build_response(const uint8_t req[COOP_STUN_REQ_SIZE], const struct sockaddr_in *from, uint8_t out[COOP_STUN_RESP_SIZE]) {
    wr16_be(out + 0, STUN_BINDING_RESP);
    wr16_be(out + 2, 12);   // 4-byte attr header + 8-byte XOR-MAPPED-ADDRESS (IPv4)
    wr32_be(out + 4, STUN_MAGIC_COOKIE);
    memcpy(out + 8, req + 8, 12);
    // XOR-MAPPED-ADDRESS attribute
    wr16_be(out + 20, STUN_ATTR_XORMAPPED);
    wr16_be(out + 22, 8);
    out[24] = 0;
    out[25] = 0x01;   // IPv4
    uint16_t xport = (uint16_t)(ntohs(from->sin_port) ^ (STUN_MAGIC_COOKIE >> 16));
    uint32_t xaddr = ntohl(from->sin_addr.s_addr) ^ STUN_MAGIC_COOKIE;
    wr16_be(out + 26, xport);
    wr32_be(out + 28, xaddr);
    return COOP_STUN_RESP_SIZE;
}

int coop_stun_parse_response(const uint8_t *pkt, size_t len, const uint8_t txid[12], struct sockaddr_in *mapped) {
    if (len < COOP_STUN_REQ_SIZE || rd16_be(pkt) != STUN_BINDING_RESP || rd32_be(pkt + 4) != STUN_MAGIC_COOKIE) return 0;
    if (memcmp(pkt + 8, txid, 12) != 0) return 0;
    size_t msg_len = rd16_be(pkt + 2);
    if (COOP_STUN_REQ_SIZE + msg_len > len) return 0;
    size_t pos = COOP_STUN_REQ_SIZE, end = COOP_STUN_REQ_SIZE + msg_len;
    while (pos + 4 <= end) {
        uint16_t atype = rd16_be(pkt + pos), alen = rd16_be(pkt + pos + 2);
        pos += 4;
        if (pos + alen > end) break;
        if ((atype == STUN_ATTR_XORMAPPED || atype == STUN_ATTR_MAPPED) && alen >= 8 && pkt[pos + 1] == 0x01) {
            uint16_t port = rd16_be(pkt + pos + 2);
            uint32_t ip = rd32_be(pkt + pos + 4);
            if (atype == STUN_ATTR_XORMAPPED) {
                port ^= (uint16_t)(STUN_MAGIC_COOKIE >> 16);
                ip ^= STUN_MAGIC_COOKIE;
            }
            memset(mapped, 0, sizeof *mapped);
            mapped->sin_family = AF_INET;
            mapped->sin_port = htons(port);
            mapped->sin_addr.s_addr = htonl(ip);
            return 1;
        }
        pos += (alen + 3u) & ~3u;
    }
    return 0;
}

static int coop_stun_probe(coop_sock udp_sock, const char *host, int port, int timeout_ms, char out_ip[48], int *out_port) {
    struct sockaddr_in dst;
    if (!coop_sock_ok(udp_sock) || !resolve_ipv4(host, port, &dst)) return 0;
    uint8_t req[COOP_STUN_REQ_SIZE], txid[12], pkt[512];
    coop_stun_build_request(req, txid);
    double deadline = coop_mono_s() + (double)timeout_ms / 1000.0;
    double next_send = 0;
    while (coop_mono_s() < deadline) {
        double now = coop_mono_s();
        if (now >= next_send) {
            sendto(udp_sock, (const char *)req, sizeof req, 0, (const struct sockaddr *)&dst, sizeof dst);
            next_send = now + 0.25;
        }
        int wait_ms = (int)((deadline - now) * 1000.0);
        if (wait_ms > 200) wait_ms = 200;
        if (wait_ms < 1) wait_ms = 1;
        if (!(coop_poll_rw(udp_sock, 0, wait_ms) & 1)) continue;
        struct sockaddr_in from;
        socklen_t fl = sizeof from;
        coop_ssize n = recvfrom(udp_sock, (char *)pkt, sizeof pkt, 0, (struct sockaddr *)&from, &fl);
        struct sockaddr_in mapped;
        if (n > 0 && from.sin_addr.s_addr == dst.sin_addr.s_addr && from.sin_port == dst.sin_port && coop_stun_parse_response(pkt, (size_t)n, txid, &mapped)) {
            inet_ntop(AF_INET, &mapped.sin_addr, out_ip, 48);
            *out_port = ntohs(mapped.sin_port);
            return 1;
        }
    }
    return 0;
}

// ---- Synchronous encrypted broker channel helpers

static int send_all_timeout(coop_sock s, const char *b, size_t n, int timeout_ms) {
    size_t at = 0;
    double deadline = coop_mono_s() + (double)timeout_ms / 1000.0;
    while (at < n) {
        if (!coop_send_some(s, b, n, &at)) return 0;
        if (at == n) return 1;
        int left = (int)((deadline - coop_mono_s()) * 1000.0);
        if (left <= 0 || !(coop_poll_rw(s, 1, left) & 2)) return 0;
    }
    return 1;
}

static int recv_cleartext_line(coop_sock s, char *out, size_t cap, char *extra, size_t *extra_len, size_t extra_cap, int timeout_ms) {
    char buf[512];
    size_t have = 0;
    double deadline = coop_mono_s() + (double)timeout_ms / 1000.0;
    *extra_len = 0;
    while (have + 1 < sizeof buf) {
        char *nl = memchr(buf, '\n', have);
        if (nl) {
            size_t len = (size_t)(nl - buf), consumed = len + 1;
            if (len && buf[len - 1] == '\r') len--;
            if (len >= cap) return 0;
            memcpy(out, buf, len);
            out[len] = 0;
            size_t rem = have - consumed;
            if (rem > extra_cap) return 0;
            if (rem) memcpy(extra, buf + consumed, rem);
            *extra_len = rem;
            return 1;
        }
        int left = (int)((deadline - coop_mono_s()) * 1000.0);
        if (left <= 0 || !(coop_poll_rw(s, 0, left) & 1)) return 0;
        coop_ssize k = coop_recv(s, buf + have, sizeof buf - 1 - have);
        if (k < 0 && coop_would_block()) continue;
        if (k <= 0) return 0;
        have += (size_t)k;
    }
    return 0;
}

static int coop_broker_connect(const char *broker_spec, int timeout_ms, coop_sock *out_sock, CoopStream *out_st) {
    char host[128];
    int port = COOP_BROKER_PORT, hopeless = 0;
    *out_sock = COOP_SOCK_BAD;
    coop_stream_reset(out_st);
    if (!coop_parse_host_port(broker_spec, host, sizeof host, &port, COOP_BROKER_PORT)) return 0;
    coop_sock s = coop_connect_tcp(host, port, &hopeless);
    if (!coop_sock_ok(s)) return 0;
    coop_sock_session(s);

    char line[256], extra[256];
    size_t extra_len = 0;
    if (!recv_cleartext_line(s, line, sizeof line, extra, &extra_len, sizeof extra, timeout_ms)) { coop_sock_close(s); return 0; }
    static const char prefix[] = "B v1 e=x25519:";
    uint8_t srv_pk[32], cli_sk[32], cli_pk[32], shared[32];
    if (strncmp(line, prefix, sizeof prefix - 1) || !coop_hex_decode(line + sizeof prefix - 1, srv_pk, 32)) {
        coop_sock_close(s);
        return 0;
    }
    if (!coop_x25519_keypair(cli_sk, cli_pk) || !coop_x25519(shared, cli_sk, srv_pk)) {
        coop_wipe(cli_sk, 32);
        coop_sock_close(s);
        return 0;
    }
    coop_wipe(cli_sk, 32);
    char hex[65], kx[96];
    coop_hex_encode(cli_pk, 32, hex);
    int kn = snprintf(kx, sizeof kx, "~bkx x25519:%s\n", hex);
    if (!send_all_timeout(s, kx, (size_t)kn, timeout_ms)) {
        coop_wipe(shared, 32);
        coop_sock_close(s);
        return 0;
    }
    CoopSessionKeys keys;
    coop_derive_session_keys(&keys, shared, srv_pk, cli_pk, COOP_BROKER_TAG);
    coop_wipe(shared, 32);
    coop_stream_init(out_st, keys.c2s_tcp, keys.s2c_tcp);
    coop_wipe(&keys, sizeof keys);
    *out_sock = s;
    return 1;
}

static int coop_broker_send_line(coop_sock s, CoopStream *st, const char *line, int timeout_ms) {
    char wire[2048];
    size_t n = coop_stream_seal(st, line, strlen(line), wire, sizeof wire);
    return n > 0 && send_all_timeout(s, wire, n, timeout_ms);
}

// Each command occupies one record. Read exactly that many bytes so a following room greeting stays on the socket.
static int coop_broker_recv_line(coop_sock s, CoopStream *st, char *out, size_t cap, int timeout_ms) {
    char raw[512];
    size_t have = 0, need = 2;
    double deadline = coop_mono_s() + timeout_ms / 1000.0;
    while (have < need) {
        int left = (int)((deadline - coop_mono_s()) * 1000.0);
        if (left <= 0 || !(coop_poll_rw(s, 0, left) & 1)) return 0;
        coop_ssize k = coop_recv(s, raw + have, need - have);
        if (k < 0 && coop_would_block()) continue;
        if (k <= 0) return 0;
        have += (size_t)k;
        if (have == 2) {
            need = 18 + (uint8_t)raw[0] + 256u * (uint8_t)raw[1];
            if (need > sizeof raw) return 0;
        }
    }
    size_t used, n = 0;
    if (!coop_stream_open(st, raw, have, &used, out, cap, &n) || used != have || !n || out[n - 1] != '\n') return 0;
    out[n - 1] = 0;
    return 1;
}

static coop_sock open_relay(const char *broker_spec, uint64_t token) {
    coop_sock s = COOP_SOCK_BAD;
    CoopStream st;
    if (!coop_broker_connect(broker_spec, BROKER_IO_MS, &s, &st)) return COOP_SOCK_BAD;
    char req[64], resp[128];
    snprintf(req, sizeof req, "RHOST %016llx\n", (unsigned long long)token);
    if (!coop_broker_send_line(s, &st, req, BROKER_IO_MS) ||
        !coop_broker_recv_line(s, &st, resp, sizeof resp, BROKER_IO_MS) ||
        strcmp(resp, "OK") != 0) {
        coop_stream_reset(&st);
        coop_sock_close(s);
        return COOP_SOCK_BAD;
    }
    // Tear down broker encryption wrapper: socket is now raw-spliced directly to the guest for end-to-end v13 crypto.
    coop_stream_reset(&st);
    return s;
}

// ---- Guest-side room-code resolution + direct/hole-punch/relay connection

static coop_sock connect_ipv4_timeout(const char *ip, int port, int timeout_ms) {
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons((uint16_t)port)};
    if (port < 1 || port > 65535 || inet_pton(AF_INET, ip, &a.sin_addr) != 1) return COOP_SOCK_BAD;
    coop_sock s = socket(AF_INET, SOCK_STREAM, 0);
    if (!coop_sock_ok(s)) return COOP_SOCK_BAD;
    if (!coop_connect_within(s, (const struct sockaddr *)&a, sizeof a, timeout_ms)) {
        coop_sock_close(s);
        return COOP_SOCK_BAD;
    }
    return s;
}


static void punch(coop_sock udp, const struct sockaddr_in *peer) {
    if (coop_sock_ok(udp) && peer->sin_port)
        sendto(udp, "tkp1", 4, 0, (const struct sockaddr *)peer, sizeof *peer);
}

static int peer_address(struct sockaddr_in *peer, const char *ip, int port) {
    if (port < 1 || port > 65535 || inet_pton(AF_INET, ip, &peer->sin_addr) != 1) return 0;
    peer->sin_family = AF_INET;
    peer->sin_port = htons((uint16_t)port);
    return 1;
}

CoopDiscResult coop_discover_join(const char *endpoint, const char *code, coop_sock udp, CoopDiscJoined *out) {
    *out = (CoopDiscJoined){.tcp_sock = COOP_SOCK_BAD};
    char host[128], norm[COOP_ROOM_CODE_CAP], ip[48], line[192];
    int port, mapped = 0, tcp_port, udp_port, relay;
    if (!coop_parse_host_port(endpoint, host, sizeof host, &port, COOP_BROKER_PORT)) return COOP_DISC_NO_BROKER;
    if (!coop_room_code_normalize(code, norm)) return COOP_DISC_NOT_FOUND;
    coop_stun_probe(udp, host, port, 600, ip, &mapped);
    coop_sock s;
    CoopStream st;
    if (!coop_broker_connect(endpoint, BROKER_IO_MS, &s, &st)) return COOP_DISC_BROKER_UNREACHABLE;
    CoopDiscResult result = COOP_DISC_BROKER_UNREACHABLE;
    snprintf(line, sizeof line, "JOIN %s %d\n", norm, mapped);
    if (!coop_broker_send_line(s, &st, line, BROKER_IO_MS) ||
        !coop_broker_recv_line(s, &st, line, sizeof line, BROKER_IO_MS)) goto done;
    if (!strcmp(line, "ERR not_found")) { result = COOP_DISC_NOT_FOUND; goto done; }
    if (sscanf(line, "FOUND %47s %d %d %d", ip, &tcp_port, &udp_port, &relay) != 4) goto done;
    if (peer_address(&out->udp_peer, ip, udp_port)) punch(udp, &out->udp_peer);
    const char *force = getenv("TOTK_COOP_FORCE_RELAY");
    if (!force || strcmp(force, "1")) out->tcp_sock = connect_ipv4_timeout(ip, tcp_port, DIRECT_TCP_MS);
    if (coop_sock_ok(out->tcp_sock)) result = COOP_DISC_OK;
    else if (relay && coop_broker_send_line(s, &st, "RELAY\n", BROKER_IO_MS) &&
             coop_broker_recv_line(s, &st, line, sizeof line, 6000) && !strcmp(line, "OK")) {
        out->tcp_sock = s;
        out->relayed = 1;
        s = COOP_SOCK_BAD;
        result = COOP_DISC_OK;
    } else result = COOP_DISC_CONNECT_FAILED;
done:
    coop_stream_reset(&st);
    if (coop_sock_ok(s)) coop_sock_close(s);
    return result;
}

// Keep DNS, registration and outbound tunnel connects off the room thread. The broker state lives as long as the room process.
static int stopped(CoopHostBroker *b) {
    coop_mutex_lock(&b->lock);
    int end = b->stopped;
    coop_mutex_unlock(&b->lock);
    return end;
}

static void registered(CoopHostBroker *b, coop_sock s, CoopStream *st) {
    char line[192], code[COOP_ROOM_CODE_CAP], ip[48];
    snprintf(line, sizeof line, "HOST %d %s\n", b->port, b->requested[0] ? b->requested : "-");
    if (!coop_broker_send_line(s, st, line, BROKER_IO_MS) ||
        !coop_broker_recv_line(s, st, line, sizeof line, BROKER_IO_MS) ||
        strncmp(line, "CODE ", 5) || !coop_room_code_normalize(line + 5, code)) return;
    coop_mutex_lock(&b->lock);
    snprintf(b->active, sizeof b->active, "%s", code);
    coop_mutex_unlock(&b->lock);
    snprintf(b->requested, sizeof b->requested, "%s", code);
    b->log("coop: room code %s", code);
    double next_ping = 0, last = coop_mono_s();
    int sent = -1;
    while (!stopped(b)) {
        double now = coop_mono_s();
        if (now - last > BROKER_TIMEOUT_S) return;
        coop_mutex_lock(&b->lock);
        int mapped = b->mapped;
        coop_mutex_unlock(&b->lock);
        if (mapped != sent || now >= next_ping) {
            sent = mapped;
            next_ping = now + BROKER_PING_S;
            snprintf(line, sizeof line, "PING %d\n", mapped);
            if (!coop_broker_send_line(s, st, line, BROKER_IO_MS)) return;
        }
        if (!(coop_poll_rw(s, 0, 100) & 1)) continue;
        if (!coop_broker_recv_line(s, st, line, sizeof line, BROKER_IO_MS)) return;
        last = coop_mono_s();
        unsigned long long token;
        int port;
        struct sockaddr_in peer = {0};
        if (sscanf(line, "PUNCH %47s %d", ip, &port) == 2 && peer_address(&peer, ip, port)) {
            coop_mutex_lock(&b->lock);
            for (int i = 0; i < 8; i++) if (b->punch_until[i] <= now) {
                b->punch[i] = peer;
                b->punch_until[i] = now + PUNCH_DURATION_S;
                break;
            }
            coop_mutex_unlock(&b->lock);
        } else if (sscanf(line, "RELAY %llx", &token) == 1 && token) {
            coop_sock tunnel = open_relay(b->endpoint, token);
            if (!coop_sock_ok(tunnel)) continue;
            coop_mutex_lock(&b->lock);
            if (b->count < 8 && !b->stopped) b->incoming[b->count++] = tunnel;
            else coop_sock_close(tunnel);
            coop_mutex_unlock(&b->lock);
        }
    }
}

static COOP_THREAD publish(void *arg) {
    CoopHostBroker *b = arg;
    while (!stopped(b)) {
        CoopStream st;
        coop_sock s;
        if (coop_broker_connect(b->endpoint, BROKER_IO_MS, &s, &st)) {
            struct sockaddr_in addr = {0};
            socklen_t len = sizeof addr;
            if (!getpeername(s, (struct sockaddr *)&addr, &len)) {
                coop_mutex_lock(&b->lock);
                b->stun = addr;
                b->next_probe = 0;
                b->mapped = 0;
                coop_mutex_unlock(&b->lock);
            }
            registered(b, s, &st);
            coop_stream_reset(&st);
            coop_sock_close(s);
        }
        coop_mutex_lock(&b->lock);
        b->active[0] = 0;
        b->stun.sin_port = 0;
        coop_mutex_unlock(&b->lock);
        if (!stopped(b)) b->log("coop: room code unavailable, retrying registration");
        coop_wait(NULL, 0, BROKER_RETRY_S * 1000);
    }
    return 0;
}

int coop_broker_start(CoopHostBroker *b, const char *endpoint, const char *code, int port, void (*log)(const char *, ...)) {
    char host[128];
    int service;
    if (!coop_parse_host_port(endpoint, host, sizeof host, &service, COOP_BROKER_PORT) || strlen(endpoint) >= sizeof b->endpoint) return 0;
    if (code && *code && !coop_room_code_normalize(code, b->requested)) return 0;
    snprintf(b->endpoint, sizeof b->endpoint, "%s", endpoint);
    b->port = port;
    b->log = log;
    return coop_thread_start(publish, b);
}

void coop_broker_close(CoopHostBroker *b) {
    coop_mutex_lock(&b->lock);
    b->stopped = 1;
    while (b->count) coop_sock_close(b->incoming[--b->count]);
    coop_mutex_unlock(&b->lock);
}

void coop_broker_mapped(CoopHostBroker *b, const char *packet, size_t n, const struct sockaddr_in *from) {
    struct sockaddr_in mapped;
    coop_mutex_lock(&b->lock);
    if (from->sin_addr.s_addr == b->stun.sin_addr.s_addr && from->sin_port == b->stun.sin_port &&
        coop_stun_parse_response((const uint8_t *)packet, n, b->txid, &mapped)) b->mapped = ntohs(mapped.sin_port);
    coop_mutex_unlock(&b->lock);
}

coop_sock coop_broker_step(CoopHostBroker *b, coop_sock udp, double now, char code[COOP_ROOM_CODE_CAP]) {
    coop_mutex_lock(&b->lock);
    if (coop_sock_ok(udp) && b->stun.sin_port && now >= b->next_probe) {
        uint8_t req[COOP_STUN_REQ_SIZE];
        coop_stun_build_request(req, b->txid);
        sendto(udp, (const char *)req, sizeof req, 0, (struct sockaddr *)&b->stun, sizeof b->stun);
        b->next_probe = now + (b->mapped ? BROKER_PING_S : 1);
    }
    if (now >= b->next_punch) {
        for (int i = 0; i < 8; i++) if (b->punch_until[i] > now) punch(udp, &b->punch[i]);
        b->next_punch = now + 0.1;
    }
    memcpy(code, b->active, COOP_ROOM_CODE_CAP);
    coop_sock s = b->count ? b->incoming[--b->count] : COOP_SOCK_BAD;
    coop_mutex_unlock(&b->lock);
    return s;
}
