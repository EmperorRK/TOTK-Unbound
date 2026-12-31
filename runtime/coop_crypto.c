// Transport cryptography for co-op (coop_crypto.h): X25519 (RFC 7748), ChaCha20-Poly1305 (RFC 8439),
// HMAC-SHA256 / HKDF-SHA256 (RFC 2104 / RFC 5869), and framed encrypted TCP streams.
#include "coop_crypto.h"

#include "coop_net.h"
#include "sha256.h"
#include <string.h>

#include "third_party/monocypher/monocypher.h"

void coop_wipe(void *p, size_t n) { crypto_wipe(p, n); }

int coop_ct_eq(const void *a, const void *b, size_t n) {
    return n == 16 && crypto_verify16(a, b) == 0;
}

static void store32_le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24);
}
static void store64_le(uint8_t *p, uint64_t v) {
    store32_le(p, (uint32_t)v);
    store32_le(p + 4, (uint32_t)(v >> 32));
}

void coop_hex_encode(const uint8_t *in, size_t n, char *out) {
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        out[2 * i] = hex[in[i] >> 4];
        out[2 * i + 1] = hex[in[i] & 15];
    }
    out[2 * n] = 0;
}

static int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int coop_hex_decode(const char *hex, uint8_t *out, size_t n) {
    if (strlen(hex) != 2 * n) return 0;
    for (size_t i = 0; i < n; i++) {
        int hi = hex_nibble(hex[2 * i]), lo = hex_nibble(hex[2 * i + 1]);
        if (hi < 0 || lo < 0) return 0;
        out[i] = (uint8_t)(hi << 4 | lo);
    }
    return hex[2 * n] == 0;
}

int coop_x25519(uint8_t shared[32], const uint8_t priv[32], const uint8_t peer_pub[32]) {
    static const uint8_t zero[32];
    crypto_x25519(shared, priv, peer_pub);
    return crypto_verify32(shared, zero) != 0;
}

void coop_x25519_public(uint8_t pub[32], const uint8_t priv[32]) {
    crypto_x25519_public_key(pub, priv);
}

int coop_x25519_keypair(uint8_t priv[32], uint8_t pub[32]) {
    if (!coop_random_bytes(priv, 32)) return 0;
    coop_x25519_public(pub, priv);
    return 1;
}

// ---- HMAC-SHA256 & HKDF-SHA256 (RFC 2104, RFC 5869)

void coop_hmac_sha256(const void *key, size_t key_len, const void *msg, size_t msg_len, uint8_t out[32]) {
    uint8_t k[64] = {0}, pad[64], inner[32];
    if (key_len > 64) sha256(key, key_len, k);
    else if (key_len) memcpy(k, key, key_len);

    Sha256 s;
    for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x36;
    sha256_init(&s);
    sha256_update(&s, pad, 64);
    sha256_update(&s, msg, msg_len);
    sha256_final(&s, inner);

    for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x5c;
    sha256_init(&s);
    sha256_update(&s, pad, 64);
    sha256_update(&s, inner, 32);
    sha256_final(&s, out);
    coop_wipe(&s, sizeof s);

    coop_wipe(k, sizeof k);
    coop_wipe(pad, sizeof pad);
    coop_wipe(inner, sizeof inner);
}

void coop_hkdf_sha256(const void *ikm, size_t ikm_len, const void *salt, size_t salt_len,
                      const void *info, size_t info_len, uint8_t *okm, size_t okm_len) {
    uint8_t zeros[32] = {0}, prk[32], t[32], blk[256];
    if (!salt || !salt_len) salt = zeros, salt_len = 32;
    coop_hmac_sha256(salt, salt_len, ikm, ikm_len, prk);

    size_t pos = 0;
    uint8_t counter = 1;
    while (pos < okm_len) {
        // Build T(i-1) || info || counter (info_len <= 192 in all callers; fall back to heap if larger).
        size_t prev_len = counter == 1 ? 0 : 32;
        size_t need = prev_len + info_len + 1;
        uint8_t *buf = need <= sizeof blk ? blk : (uint8_t *)malloc(need);
        if (!buf) break;
        if (prev_len) memcpy(buf, t, 32);
        if (info_len) memcpy(buf + prev_len, info, info_len);
        buf[prev_len + info_len] = counter++;
        coop_hmac_sha256(prk, 32, buf, need, t);
        if (buf != blk) coop_wipe(buf, need), free(buf);
        size_t take = okm_len - pos < 32 ? okm_len - pos : 32;
        memcpy(okm + pos, t, take);
        pos += take;
    }
    coop_wipe(prk, sizeof prk);
    coop_wipe(t, sizeof t);
    coop_wipe(blk, sizeof blk);
}

// Each record has its own counter nonce. Start a fresh IETF context for each one.
void coop_aead_seal(const uint8_t key[32], const uint8_t nonce[12], const void *aad, size_t aad_len,
                    const void *plain, size_t plain_len, uint8_t *ct, uint8_t tag[16]) {
    crypto_aead_ctx ctx;
    crypto_aead_init_ietf(&ctx, key, nonce);
    crypto_aead_write(&ctx, ct, tag, aad, aad_len, plain, plain_len);
    crypto_wipe(&ctx, sizeof ctx);
}

int coop_aead_open(const uint8_t key[32], const uint8_t nonce[12], const void *aad, size_t aad_len,
                   const uint8_t *ct, size_t ct_len, const uint8_t tag[16], uint8_t *plain) {
    crypto_aead_ctx ctx;
    crypto_aead_init_ietf(&ctx, key, nonce);
    int ok = crypto_aead_read(&ctx, plain, tag, aad, aad_len, ct, ct_len) == 0;
    crypto_wipe(&ctx, sizeof ctx);
    if (!ok) crypto_wipe(plain, ct_len);
    return ok;
}

// ---- Session key derivation & password proofs

void coop_derive_session_keys(CoopSessionKeys *out, const uint8_t shared[32],
                              const uint8_t srv_pk[32], const uint8_t cli_pk[32], uint8_t tag_byte) {
    static const char salt[] = "totk-coop-v13-kdf";
    uint8_t info[13 + 32 + 32 + 1], okm[128];
    memcpy(info, "totk-coop-v13", 13);
    memcpy(info + 13, srv_pk, 32);
    memcpy(info + 45, cli_pk, 32);
    info[77] = tag_byte;
    coop_hkdf_sha256(shared, 32, salt, sizeof salt - 1, info, sizeof info, okm, sizeof okm);
    memcpy(out->c2s_tcp, okm + 0,  32);
    memcpy(out->s2c_tcp, okm + 32, 32);
    memcpy(out->c2s_udp, okm + 64, 32);
    memcpy(out->s2c_udp, okm + 96, 32);
    coop_wipe(okm, sizeof okm);
}

int coop_password_key(const char *password, uint8_t out[32]) {
    memset(out, 0, 32);
    if (!password || !*password) return 0;
    Sha256 s;
    sha256_init(&s);
    sha256_update(&s, "totk-coop-pw-v13:", 17);
    sha256_update(&s, password, strlen(password));
    sha256_final(&s, out);
    coop_wipe(&s, sizeof s);
    return 1;
}

void coop_password_proof(const uint8_t pw_key[32], const uint8_t srv_pk[32],
                         const uint8_t cli_pk[32], uint8_t id, uint8_t out[COOP_PW_PROOF_BYTES]) {
    uint8_t msg[18 + 32 + 32 + 1], mac[32];
    memcpy(msg, "totk-coop-auth-v13", 18);
    memcpy(msg + 18, srv_pk, 32);
    memcpy(msg + 50, cli_pk, 32);
    msg[82] = id;
    coop_hmac_sha256(pw_key, 32, msg, sizeof msg, mac);
    memcpy(out, mac, COOP_PW_PROOF_BYTES);
    coop_wipe(mac, sizeof mac);
}

// ---- Framed encrypted TCP stream

void coop_stream_reset(CoopStream *st) {
    coop_wipe(st, sizeof *st);
}

void coop_stream_init(CoopStream *st, const uint8_t tx_key[32], const uint8_t rx_key[32]) {
    coop_stream_reset(st);
    memcpy(st->tx_key, tx_key, 32);
    memcpy(st->rx_key, rx_key, 32);
    st->active = 1;
}

static void make_tcp_nonce(uint64_t seq, uint8_t nonce[12]) {
    memset(nonce, 0, 4);
    store64_le(nonce + 4, seq);
}

size_t coop_stream_seal(CoopStream *st, const void *plain, size_t plain_len, char *out, size_t out_cap) {
    if (!st->active || !plain_len) return 0;
    const uint8_t *p = (const uint8_t *)plain;
    size_t written = 0;
    while (plain_len) {
        if (st->tx_seq == UINT64_MAX) return 0;
        size_t chunk = plain_len > COOP_CRYPT_CHUNK ? COOP_CRYPT_CHUNK : plain_len;
        size_t rec = COOP_CRYPT_HDR + chunk + COOP_CRYPT_TAG;
        if (written + rec > out_cap) return 0;
        uint8_t *dst = (uint8_t *)out + written;
        dst[0] = (uint8_t)(chunk & 0xff);
        dst[1] = (uint8_t)(chunk >> 8);
        uint8_t nonce[12];
        make_tcp_nonce(st->tx_seq++, nonce);
        coop_aead_seal(st->tx_key, nonce, dst, COOP_CRYPT_HDR, p, chunk, dst + COOP_CRYPT_HDR, dst + COOP_CRYPT_HDR + chunk);
        written += rec;
        p += chunk;
        plain_len -= chunk;
    }
    return written;
}

int coop_stream_open(CoopStream *st, const char *raw, size_t raw_len, size_t *raw_used,
                     char *plain_out, size_t plain_cap, size_t *plain_have) {
    size_t used = 0;
    *raw_used = 0;
    if (!st->active) return 0;
    while (used < raw_len || st->rx_have >= COOP_CRYPT_HDR) {
        if (st->rx_have < COOP_CRYPT_HDR) {
            size_t take = COOP_CRYPT_HDR - st->rx_have;
            if (take > raw_len - used) take = raw_len - used;
            if (!take) break;
            memcpy(st->rx_buf + st->rx_have, raw + used, take);
            st->rx_have += take, used += take;
            if (st->rx_have < COOP_CRYPT_HDR) break;
        }
        size_t plen = (size_t)st->rx_buf[0] | ((size_t)st->rx_buf[1] << 8);
        if (!plen || plen > COOP_CRYPT_CHUNK) return 0;
        if (*plain_have + plen > plain_cap) break;   // caller drains plain_out first
        size_t rec = COOP_CRYPT_HDR + plen + COOP_CRYPT_TAG;
        if (st->rx_have < rec) {
            size_t take = rec - st->rx_have;
            if (take > raw_len - used) take = raw_len - used;
            if (take) memcpy(st->rx_buf + st->rx_have, raw + used, take), st->rx_have += take, used += take;
            if (st->rx_have < rec) break;
        }
        if (st->rx_seq == UINT64_MAX) return 0;
        uint8_t nonce[12];
        make_tcp_nonce(st->rx_seq++, nonce);
        if (!coop_aead_open(st->rx_key, nonce, st->rx_buf, COOP_CRYPT_HDR,
                            st->rx_buf + COOP_CRYPT_HDR, plen,
                            st->rx_buf + COOP_CRYPT_HDR + plen,
                            (uint8_t *)plain_out + *plain_have))
            return 0;
        *plain_have += plen;
        st->rx_have = 0;
    }
    *raw_used = used;
    return 1;
}
