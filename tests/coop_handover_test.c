// Unit test for player-hosted room backup-host announcements (~host) and handover promotion.
//   clang -std=gnu2x -Wall -Wextra -O1 -Iruntime tests/coop_handover_test.c runtime/coop_relay.c \
//     runtime/coop_world.c runtime/coop_areas.c -o t_handover -lws2_32 -lbcrypt
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "coop_net.h"
#include "coop_relay.h"

#ifdef _WIN32
static void nap(int ms) { Sleep((DWORD)ms); }
#else
#include <unistd.h>
static void nap(int ms) { usleep((useconds_t)ms * 1000u); }
#endif

static void quiet_log(const char *fmt, ...) { (void)fmt; }
static int g_port;

static COOP_THREAD run_hosted(void *arg) {
    (void)arg;
    relay_run(&(RelayOptions){.hooks = {.log = quiet_log}, .port = g_port, .local_only = 1, .first_id = 1, .players = 4,
                              .hosted = 1, .initial_moons = 3, .initial_rests = 5, .most_damage = 1000, .mods = "any"});
    return 0;
}

typedef struct {
    coop_sock s;
    char buf[4096];
    size_t have;
} Conn;

static int read_until(Conn *c, const char *prefix, char *out, size_t cap) {
    for (int tries = 0; tries < 200; tries++) {
        char *nl;
        while ((nl = memchr(c->buf, '\n', c->have))) {
            size_t len = (size_t)(nl - c->buf);
            char line[512];
            size_t copy = len < sizeof line - 1 ? len : sizeof line - 1;
            memcpy(line, c->buf, copy);
            line[copy] = 0;
            size_t rest = c->have - (len + 1);
            memmove(c->buf, nl + 1, rest);
            c->have = rest;
            if (!strncmp(line, prefix, strlen(prefix))) {
                snprintf(out, cap, "%s", line);
                return 1;
            }
        }
        coop_ssize n = recv(c->s, c->buf + c->have, (int)(sizeof c->buf - 1 - c->have), 0);
        if (n <= 0) {
            if (n < 0 && coop_would_block()) { nap(10); continue; }
            return 0;
        }
        c->have += (size_t)n;
    }
    return 0;
}

static Conn join_local(int port) {
    Conn c = {.s = COOP_SOCK_BAD};
    int hopeless = 0;
    for (int i = 0; i < 100 && !coop_sock_ok(c.s); i++) {
        c.s = coop_connect_tcp("127.0.0.1", port, &hopeless);
        if (!coop_sock_ok(c.s)) nap(20);
    }
    if (!coop_sock_ok(c.s)) return c;
    coop_nonblocking(c.s);
    char hello[64];
    int n = snprintf(hello, sizeof hello, "%s%d m=any p=0000000000000000\n", COOP_PROTO_LINE, COOP_PROTO);
    send(c.s, hello, n, 0);
    return c;
}

int main(void) {
    if (!coop_net_init()) { fprintf(stderr, "no net\n"); return 1; }
    coop_sock probe = coop_listen_tcp(0, 1);
    struct sockaddr_in a;
    socklen_t al = sizeof a;
    if (!coop_sock_ok(probe) || getsockname(probe, (struct sockaddr *)&a, &al)) return 1;
    g_port = ntohs(a.sin_port);
    coop_sock_close(probe);

    if (!coop_thread_start(run_hosted, NULL)) return 1;
    nap(80);

    Conn p1 = join_local(g_port);
    char line[128] = "";
    if (!coop_sock_ok(p1.s) || !read_until(&p1, "c 0 3 5 2", line, sizeof line)) {
        fprintf(stderr, "FAIL: initial moons/rests not preserved: '%s'\n", line);
        relay_stop();
        return 1;
    }
    if (!read_until(&p1, "~host 1 127.0.0.1 ", line, sizeof line)) {
        fprintf(stderr, "FAIL: p1 did not receive ~host 1: '%s'\n", line);
        relay_stop();
        return 1;
    }

    Conn p2 = join_local(g_port);
    if (!coop_sock_ok(p2.s) || !read_until(&p2, "~host 1 127.0.0.1 ", line, sizeof line)) {
        fprintf(stderr, "FAIL: p2 did not receive ~host 1: '%s'\n", line);
        relay_stop();
        return 1;
    }

    // Spoofed ~host from a client must never be relayed.
    const char *spoof = "~host 2 9.9.9.9 1234\nE 1 ok\n";
    send(p2.s, spoof, (int)strlen(spoof), 0);
    if (!read_until(&p1, "E 1 ok", line, sizeof line)) {
        fprintf(stderr, "FAIL: marker line missing\n");
        relay_stop();
        return 1;
    }

    // When p1 leaves, p2 becomes the new backup host (~host 2 ...).
    coop_sock_close(p1.s);
    if (!read_until(&p2, "~host 2 127.0.0.1 ", line, sizeof line)) {
        fprintf(stderr, "FAIL: p2 did not become backup host: '%s'\n", line);
        relay_stop();
        return 1;
    }

    coop_sock_close(p2.s);
    relay_stop();
    nap(100);
    printf("coop_handover_test: ok\n");
    return 0;
}
