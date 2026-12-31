// The datagram channel (coop_fast.h) between two ends over this computer's own network, with a clock of our own.
#include <assert.h>
#include <stdio.h>
#include "coop_fast.h"

static CoopFast room, game;
static coop_sock rs, gs;
static double now = 100;
static char out[COOP_FAST_LINE + 1];

static void open_both(uint64_t key) {   // what one end locks with, the other opens with
    static const uint8_t up[32] = {1, 2, 3}, down[32] = {4, 5, 6};
    coop_fast_open(&room, key, 2, down, up, now), coop_fast_open(&game, key, 2, up, down, now);
}
static size_t get(coop_sock s, char *d) {   // the next datagram; 0: none
    for (int i = 0; i < 50; i++) {
        coop_ssize n = recv(s, d, COOP_FAST_MOST, 0);
        if (n > 0) return (size_t)n;
        CoopWait w = coop_wait_for(s, 0);
        if (!coop_wait(&w, 1, 2) && i > 2) break;
    }
    return 0;
}
static const char *hear(CoopFast *f, coop_sock s) {   // all that waits; the last line
    static char line[COOP_FAST_LINE + 1];
    char d[COOP_FAST_MOST];
    int ours;
    *line = 0;
    for (size_t n; (n = get(s, d));) if (coop_fast_take(f, d, n, now, out, &ours)) strcpy(line, out);
    return line;
}
static void beats(int n) {
    for (int i = 0; i < n; i++) now += .25, coop_fast_beat(&game, gs, now), hear(&room, rs), coop_fast_beat(&room, rs, now), hear(&game, gs);
}
static struct sockaddr_in where(coop_sock s) {
    struct sockaddr_in a;
    socklen_t n = sizeof a;
    assert(!getsockname(s, (struct sockaddr *)&a, &n));
    return coop_ipv4(INADDR_LOOPBACK, ntohs(a.sin_port));
}

int main(void) {
    rs = coop_listen_udp(0, 1), gs = coop_listen_udp(0, 1);
    assert(coop_sock_ok(rs) && coop_sock_ok(gs));
    open_both(0x1234567890abcdefull);
    game.to = where(rs), game.known = 1, room.to = where(gs), room.known = 1;
    const char *pose = "P\t2\t100\tx\n", *voice = "@2 abc\n";
    assert(!coop_fast_send(&game, gs, pose, strlen(pose), now));   // nobody answered yet
    beats(2);
    assert(coop_fast_up(&game, now) && coop_fast_up(&room, now) && game.rtt < 5);
    assert(coop_fast_send(&game, gs, pose, strlen(pose), now) && !strcmp(hear(&room, rs), "P\t2\t100\tx"));
    assert(coop_fast_send(&game, gs, voice, strlen(voice), now) && !strcmp(hear(&room, rs), "@2 abc"));
    assert(!coop_fast_send(&game, gs, "H 5 10 0 1\n", 11, now) && !coop_fast_send(&game, gs, "E 5 name\n", 9, now));   // what happened never goes this way

    // a long one comes in parts, whatever their order; without one of them not at all
    static char big[3000], d[3][COOP_FAST_MOST];
    size_t n[3];
    int ours;
    memset(big, 'b', sizeof big), memcpy(big, "P\t2\t101\t", 8), big[2999] = '\n';
    assert(coop_fast_send(&game, gs, big, 3000, now));
    for (int i = 0; i < 3; i++) assert((n[i] = get(rs, d[i])));
    assert(!coop_fast_take(&room, d[2], n[2], now, out, &ours) && !coop_fast_take(&room, d[0], n[0], now, out, &ours));
    assert(coop_fast_take(&room, d[1], n[1], now, out, &ours) == 2999 && !memcmp(out, big, 2999));
    for (int i = 0; i < 3; i++) assert(!coop_fast_take(&room, d[i], n[i], now, out, &ours));   // twice
    now += 1, beats(1);
    assert(coop_fast_send(&game, gs, big, 3000, now));
    for (int i = 0; i < 3; i++) assert((n[i] = get(rs, d[i])));
    assert(!coop_fast_take(&room, d[0], n[0], now, out, &ours));
    assert(coop_fast_send(&game, gs, pose, strlen(pose), now) && *hear(&room, rs));
    assert(!coop_fast_take(&room, d[1], n[1], now, out, &ours) && !coop_fast_take(&room, d[2], n[2], now, out, &ours));   // overtaken

    // whole bones go both ways, those told from them only this one
#define BONES(b) "P\t2\t1\tx\ty\tz\tq\ta\ts\tr\tv\t" b "\tg\t\t\tl\n"
    assert(!coop_fast_send(&game, gs, BONES("QUJD"), strlen(BONES("QUJD")), now) && *hear(&room, rs));
    assert(coop_fast_send(&game, gs, BONES("*QUJD"), strlen(BONES("*QUJD")), now) && *hear(&room, rs));

    // strangers: one bit changed anywhere in it, cut short, random bytes
    char bad[COOP_FAST_MOST];
    assert(coop_fast_send(&game, gs, pose, strlen(pose), now) && (n[0] = get(rs, d[0])));
    uint32_t came = room.came;
    for (size_t i = 0; i < n[0]; i++) {
        memcpy(bad, d[0], n[0]);
        assert(!coop_fast_take(&room, bad, i, now, out, &ours) && !ours);
        bad[i] ^= 1;
        assert(!coop_fast_take(&room, bad, n[0], now, out, &ours) && !ours);
    }
    assert(room.came == came);
    assert(coop_fast_take(&room, d[0], n[0], now, out, &ours) && ours && room.came == came + 1);   // none of them spoiled the real one
    srand(1);
    for (int i = 0; i < 200000; i++) {   // with the right key, but anything after it
        size_t k = COOP_FAST_HEAD + (size_t)rand() % (i % 9 ? 60 : COOP_FAST_BODY);
        memcpy(bad, d[0], COOP_FAST_HEAD);
        bad[4] = (char)(rand() % 3), bad[6] = (char)rand();
        coop_fast_u32_(bad + 8, room.replay_max + 1 + (uint32_t)rand() % 3);
        for (size_t j = COOP_FAST_HEAD; j < k; j++) bad[j] = rand() % 8 ? "P@\t23 \n*"[rand() % 8] : (char)rand();
        uint8_t nonce[12], body[COOP_FAST_BODY];
        size_t m = k - COOP_FAST_HEAD;
        memcpy(body, bad + COOP_FAST_HEAD, m), coop_fast_nonce_(bad, nonce);
        coop_aead_seal(room.rx_key, nonce, bad, COOP_FAST_HEAD, body, m, (uint8_t *)bad + COOP_FAST_HEAD, (uint8_t *)bad + k);
        size_t got = coop_fast_take(&room, bad, k + COOP_FAST_TAG, now, out, &ours);
        assert(ours);
        assert(got <= COOP_FAST_LINE && (!got || ((*out == 'P' || *out == '@') && !memchr(out, '\n', got) && !out[got])));
    }

    // much is lost: less goes this way; nothing answers: TCP
    open_both(7);
    game.to = where(rs), game.known = 1, room.to = where(gs), room.known = 1;
    beats(2);
    double rate = game.rate;
    for (int i = 0; i < 12; i++) {
        for (int k = 0; k < 40; k++) {
            game.budget = 1e6, game.budget_at = now, coop_fast_send(&game, gs, pose, strlen(pose), now);
            size_t m = get(rs, bad);
            if (k % 4) coop_fast_take(&room, bad, m, now, out, &ours);
        }
        beats(1);
    }
    assert(game.rate < rate / 4 && game.lost_percent > 15 && game.lost_percent < 30);
    game.rate = COOP_FAST_LEAST, game.budget = 100, game.budget_at = now;
    assert(coop_fast_send(&game, gs, big, 3000, now) && !*hear(&room, rs));   // more than fits: left out
    assert(!coop_fast_send(&game, gs, BONES("QUJD"), strlen(BONES("QUJD")), now));   // but never what later ones need
    now += 2.1;
    assert(!coop_fast_up(&game, now) && !coop_fast_send(&game, gs, pose, strlen(pose), now));
    beats(2);
    assert(coop_fast_up(&game, now));
    puts("Datagram channel: poses, voice, parts, strangers, loss and silence passed");
}
