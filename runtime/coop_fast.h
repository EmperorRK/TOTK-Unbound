// Encrypted datagrams beside a player's connection, for what is only worth something while it is new: poses and voice.
// In TCP one lost packet holds up everything behind it; here it is just missing, and the next pose is there 16 ms later.
// Everything that happened (hits, items, progress, chat) stays with TCP.
//
// Each datagram is authenticated and encrypted with ChaCha20-Poly1305 using the directional UDP keys derived from the
// connection's X25519 handshake, with a 64-packet sliding anti-replay window. The room sends a 64-bit routing token
// ("u <key>") over the encrypted TCP stream; datagrams without a matching token and valid Poly1305 tag are ignored.
//
// Wire layout ("tkf2"): "tkf2"(4), kind(1), player(1), part(1), 0(1), number(4 LE), key(8 LE), ciphertext(n), tag(16).
// AAD is the 20-byte header; nonce is key(8 LE) || number(4 LE). No socket is made here; callers hold the lock.
#pragma once
#include "coop_crypto.h"
#include "coop_net.h"
#include "coop_outq.h"

enum { COOP_FAST_HEAD = 20, COOP_FAST_TAG = COOP_CRYPT_TAG, COOP_FAST_BODY = 1164,
       COOP_FAST_MOST = COOP_FAST_HEAD + COOP_FAST_BODY + COOP_FAST_TAG,   // 1200 B: fits inside Tailscale (1252) and internet MTU (1280)
       COOP_FAST_PARTS = 4, COOP_FAST_LINE = COOP_FAST_PARTS * COOP_FAST_BODY, COOP_FAST_SPEAKERS = 10 };
enum { COOP_FAST_BEAT, COOP_FAST_TEXT };   // kind
enum { COOP_FAST_LEAST = 16 << 10, COOP_FAST_FIRST = 128 << 10, COOP_FAST_FULL = 512 << 10 };   // bytes a second
static const double kCoopFastBeat = 0.25, kCoopFastSilent = 2.0;

typedef struct {
    uint64_t key;                // 0: no channel
    int id;                      // the player at the far end of the room's connection
    uint8_t tx_key[32], rx_key[32];
    struct sockaddr_in to;
    int known;                   // to is
    uint32_t number;             // of the last datagram sent
    double beat_at;              // when the next is due
    double confirmed;            // when the other side last said that it hears this one
    // what came
    uint32_t newest, came;       // the highest number; how many
    uint32_t replay_max;         // anti-replay sliding window highest authenticated number
    uint64_t replay_mask;        // bit i set if (replay_max - i) was seen
    double heard;
    uint32_t their_ms;           // the clock of their last beat, and when it came: they learn the round trip from it
    uint32_t last[2][COOP_FAST_SPEAKERS];   // the number of each one's newest pose and voice
    struct { uint32_t first; int parts, have; size_t n[COOP_FAST_PARTS]; char b[COOP_FAST_PARTS][COOP_FAST_BODY]; } part;
    // what the way carries
    double rate, budget, budget_at;
    uint32_t told_newest, told_came;        // of the beat before
    unsigned rtt, least_rtt, lost_percent;
    uint64_t sent, received;                // bytes
} CoopFast;

static inline void coop_fast_open(CoopFast *f, uint64_t key, int id, const uint8_t tx_key[32], const uint8_t rx_key[32], double now) {
    memset(f, 0, sizeof *f);
    f->key = key, f->id = id, f->rate = COOP_FAST_FIRST, f->budget = COOP_FAST_FIRST / 4, f->budget_at = now, f->confirmed = f->heard = -1e9;
    memcpy(f->tx_key, tx_key, 32), memcpy(f->rx_key, rx_key, 32);
}
static inline int coop_fast_up(const CoopFast *f, double now) { return f->key && f->known && f->number < UINT32_MAX && now - f->confirmed < kCoopFastSilent; }

static inline void coop_fast_u32_(char *b, uint32_t v) { for (int i = 0; i < 4; i++) b[i] = (char)(v >> 8 * i); }
static inline uint32_t coop_fast_get_(const char *b) {
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) v |= (uint32_t)(unsigned char)b[i] << 8 * i;
    return v;
}
static inline void coop_fast_nonce_(const char *hdr, uint8_t nonce[12]) {
    memcpy(nonce, hdr + 12, 8);       // 8-byte session token (LE)
    memcpy(nonce + 8, hdr + 8, 4);    // 4-byte monotonic sequence number (LE)
}
static inline size_t coop_fast_write_(CoopFast *f, char *d, int kind, int part, const char *body, size_t n) {
    if (f->number == UINT32_MAX || n > COOP_FAST_BODY) return 0;
    memcpy(d, "tkf2", 4), d[4] = (char)kind, d[5] = (char)f->id, d[6] = (char)part, d[7] = 0;
    coop_fast_u32_(d + 8, ++f->number), coop_fast_u32_(d + 12, (uint32_t)f->key), coop_fast_u32_(d + 16, (uint32_t)(f->key >> 32));
    uint8_t nonce[12];
    coop_fast_nonce_(d, nonce);
    coop_aead_seal(f->tx_key, nonce, d, COOP_FAST_HEAD, body, n, (uint8_t *)d + COOP_FAST_HEAD, (uint8_t *)d + COOP_FAST_HEAD + n);
    return COOP_FAST_HEAD + n + COOP_FAST_TAG;
}
static inline void coop_fast_out_(CoopFast *f, coop_sock s, const char *d, size_t n) {   // one that does not go now is as good as lost
    if (!n) return;
    sendto(s, d, (int)n, 0, (const struct sockaddr *)&f->to, sizeof f->to);
    f->sent += n;
}

// ---- beats: this side's clock, the other's last one and how long ago it came, the highest number and how many came, and 1 if any did lately
static inline void coop_fast_beat(CoopFast *f, coop_sock s, double now) {
    char b[24], d[COOP_FAST_MOST];
    if (!f->key || !f->known || f->number == UINT32_MAX || now < f->beat_at) return;
    f->beat_at = now + kCoopFastBeat;
    int hears = now - f->heard < kCoopFastSilent;
    coop_fast_u32_(b, (uint32_t)(uint64_t)(now * 1000)), coop_fast_u32_(b + 4, f->their_ms);
    coop_fast_u32_(b + 8, hears ? (uint32_t)((now - f->heard) * 1000) : 0), coop_fast_u32_(b + 12, f->newest), coop_fast_u32_(b + 16, f->came);
    coop_fast_u32_(b + 20, (uint32_t)hears);
    coop_fast_out_(f, s, d, coop_fast_write_(f, d, COOP_FAST_BEAT, 1, b, sizeof b));
}
static inline void coop_fast_beaten_(CoopFast *f, const char *b, double now) {
    uint32_t newest = coop_fast_get_(b + 12), came = coop_fast_get_(b + 16), of = newest - f->told_newest, got = came - f->told_came;
    f->their_ms = coop_fast_get_(b), f->heard = now;
    if (!coop_fast_get_(b + 20)) return;
    f->confirmed = now;
    uint32_t took = (uint32_t)(uint64_t)(now * 1000) - coop_fast_get_(b + 4) - coop_fast_get_(b + 8);
    if (took < 60000) {
        f->rtt = took;
        if (!f->least_rtt || took < f->least_rtt) f->least_rtt = took ? took : 1;
    }
    if (of < 20 || of > 1u << 20) { if (of > 1u << 20) f->told_newest = newest, f->told_came = came; return; }   // too few to say anything
    unsigned lost = got < of ? (of - got) * 100 / of : 0;
    f->told_newest = newest, f->told_came = came;
    f->lost_percent = (3 * f->lost_percent + lost + 2) / 4;
    // A radio loses some of everything; a full line loses much, or first lets everything wait.
    if (lost > 12 || f->rtt > f->least_rtt + 150) f->rate = f->rate * .7 > COOP_FAST_LEAST ? f->rate * .7 : COOP_FAST_LEAST;
    else if (lost < 6) f->rate = f->rate * 1.1 < COOP_FAST_FULL ? f->rate * 1.1 : COOP_FAST_FULL;
}

// ---- lines
static inline int coop_fast_speaker_(const char *s, size_t n, int *voice) {   // whose pose or voice this is; -1: neither
    *voice = n > 3 && *s == '@';
    int id = n > 3 && (*voice || (*s == 'P' && s[1] == '\t')) ? s[*voice ? 1 : 2] - '0' : -1;
    return id < COOP_FAST_SPEAKERS ? id : -1;
}
static inline int coop_fast_whole_(const char *s, size_t n) {   // a pose with bones that later ones are told from
    static const int field[] = {11, 13, 14};
    for (int i = 0; *s == 'P' && i < 3; i++) {
        size_t len;
        const char *f = coop_outq_tab_(s, n, field[i], &len);
        if (f && len > 1 && !memchr(f, '*', len)) return 1;
    }
    return 0;
}
// Sends a line of the kind that goes this way. 1: it is on its way, or left out; 0: it has to go by TCP, which a pose with whole bones always
// does too, since for the next two seconds the others mean nothing without it.
static inline int coop_fast_send(CoopFast *f, coop_sock s, const char *line, size_t n, double now) {
    int voice;
    if (coop_fast_speaker_(line, n, &voice) < 0 || n > COOP_FAST_LINE || !coop_fast_up(f, now)) return 0;
    f->budget += (now - f->budget_at) * f->rate, f->budget_at = now;
    if (f->budget > f->rate / 4) f->budget = f->rate / 4;
    int parts = (int)((n + COOP_FAST_BODY - 1) / COOP_FAST_BODY);
    int whole = coop_fast_whole_(line, n);
    size_t bones = 1;
    if (!voice && !whole) coop_outq_tab_(line, n, 11, &bones);
    if (f->budget < (bones ? (double)n : f->rate / 12)) return !whole;
    f->budget -= (double)(n + (size_t)parts * (COOP_FAST_HEAD + COOP_FAST_TAG + 28));   // 28: what IP and UDP add
    for (int i = 0; i < parts; i++) {
        char d[COOP_FAST_MOST];
        size_t at = (size_t)i * COOP_FAST_BODY, k = n - at < COOP_FAST_BODY ? n - at : COOP_FAST_BODY;
        coop_fast_out_(f, s, d, coop_fast_write_(f, d, COOP_FAST_TEXT, i << 4 | parts, line + at, k));
    }
    return !whole;
}

// The player a datagram says it is from, for the room to find its seat; -1: not one of ours.
static inline int coop_fast_from(const char *d, size_t n) {
    return n >= COOP_FAST_HEAD + COOP_FAST_TAG && n <= COOP_FAST_MOST && !memcmp(d, "tkf2", 4) ? (unsigned char)d[5] : -1;
}
static inline int coop_fast_replay_ok_(const CoopFast *f, uint32_t number) {
    if (!number) return 0;
    if (!f->replay_max || number > f->replay_max) return 1;
    uint32_t diff = f->replay_max - number;
    return diff < 64 && !((f->replay_mask >> diff) & 1ull);
}
static inline void coop_fast_replay_mark_(CoopFast *f, uint32_t number) {
    if (!f->replay_max) f->replay_max = number, f->replay_mask = 1ull;
    else if (number > f->replay_max) {
        uint32_t diff = number - f->replay_max;
        f->replay_mask = diff >= 64 ? 1ull : ((f->replay_mask << diff) | 1ull);
        f->replay_max = number;
    } else f->replay_mask |= 1ull << (f->replay_max - number);
}
// A datagram that came. Returns the length of the whole new line in out (COOP_FAST_LINE + 1 bytes, a 0 in place of its newline);
// 0: nothing to read. *ours: it had the right key, was not replayed, and passed Poly1305 authentication.
static inline size_t coop_fast_take(CoopFast *f, const char *d, size_t n, double now, char *out, int *ours) {
    *ours = 0;
    if (!f->key || coop_fast_from(d, n) != f->id || coop_fast_get_(d + 12) != (uint32_t)f->key || coop_fast_get_(d + 16) != (uint32_t)(f->key >> 32))
        return 0;
    uint32_t number = coop_fast_get_(d + 8);
    if (!coop_fast_replay_ok_(f, number)) return 0;
    size_t plen = n - COOP_FAST_HEAD - COOP_FAST_TAG;
    uint8_t nonce[12], plain[COOP_FAST_BODY];
    coop_fast_nonce_(d, nonce);
    if (!coop_aead_open(f->rx_key, nonce, d, COOP_FAST_HEAD, (const uint8_t *)d + COOP_FAST_HEAD, plen,
                        (const uint8_t *)d + COOP_FAST_HEAD + plen, plain))
        return 0;
    coop_fast_replay_mark_(f, number);
    *ours = 1;
    int kind = d[4], part = (unsigned char)d[6] >> 4, parts = d[6] & 15, newer = (int32_t)(number - f->newest) > 0;
    const char *body = (const char *)plain;
    f->received += n, f->came++;
    if (newer) f->newest = number;
    if (kind == COOP_FAST_BEAT) {
        if (plen == 24 && newer) coop_fast_beaten_(f, body, now);
        return 0;
    }
    if (kind != COOP_FAST_TEXT || part >= parts || parts > COOP_FAST_PARTS || !plen) return 0;
    uint32_t first = number - (uint32_t)part;
    size_t all = 0;
    if (parts == 1) memcpy(out, body, all = plen);
    else {
        if (f->part.first != first || f->part.parts != parts) {   // one line at a time: parts of two mixed up are a line lost
            if (f->part.parts && (int32_t)(first - f->part.first) < 0) return 0;
            f->part.first = first, f->part.parts = parts, f->part.have = 0;
        }
        memcpy(f->part.b[part], body, f->part.n[part] = plen), f->part.have |= 1 << part;
        if (f->part.have != (1 << parts) - 1) return 0;
        for (int i = 0; i < parts; i++) memcpy(out + all, f->part.b[i], f->part.n[i]), all += f->part.n[i];
        f->part.have = 0;
    }
    int voice, who = coop_fast_speaker_(out, all, &voice);
    if (who < 0 || out[all - 1] != '\n' || memchr(out, '\n', all - 1)) return 0;
    if (f->last[voice][who] && (int32_t)(first - f->last[voice][who]) <= 0) return 0;   // overtaken by a newer one, or here already
    f->last[voice][who] = first;
    out[all - 1] = 0;
    return all - 1;
}
