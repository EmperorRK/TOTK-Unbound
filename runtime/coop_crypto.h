// Transport encryption for co-op TCP and UDP streams (coop_crypto.c):
// - X25519 ephemeral Diffie-Hellman key exchange (RFC 7748)
// - HKDF-SHA256 key derivation and HMAC-SHA256 password proof (RFC 2104, RFC 5869)
// - ChaCha20-Poly1305 AEAD (RFC 8439) for framed TCP records and UDP datagrams
// Monocypher and the runtime SHA-256 implementation, verified against RFC test vectors in tests/coop_crypto_test.c.
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    COOP_CRYPT_KEY = 32,
    COOP_CRYPT_NONCE = 12,
    COOP_CRYPT_TAG = 16,
    COOP_CRYPT_HDR = 2,          // 16-bit LE plaintext length prefix on encrypted TCP records
    COOP_CRYPT_CHUNK = 16384,    // max plaintext bytes per encrypted TCP record
    COOP_CRYPT_REC_MAX = COOP_CRYPT_HDR + COOP_CRYPT_CHUNK + COOP_CRYPT_TAG,
    COOP_PW_PROOF_BYTES = 16,    // 128-bit transcript-bound password proof (32 hex chars)
};

// Erase secret material in a way the compiler will not elide.
void coop_wipe(void *p, size_t n);
// Constant-time equality for 16-byte tags/proofs; 1 if equal, 0 if not.
int coop_ct_eq(const void *a, const void *b, size_t n);

// Hex helpers (lowercase). hex_decode returns 1 on exact-length valid hex, 0 otherwise.
void coop_hex_encode(const uint8_t *in, size_t n, char *out);
int coop_hex_decode(const char *hex, uint8_t *out, size_t n);

// X25519 (RFC 7748). coop_x25519 returns 1 on valid non-zero shared secret, 0 on low-order point.
void coop_x25519_public(uint8_t pub[32], const uint8_t priv[32]);
int coop_x25519(uint8_t shared[32], const uint8_t priv[32], const uint8_t peer_pub[32]);
int coop_x25519_keypair(uint8_t priv[32], uint8_t pub[32]);

// HMAC-SHA256 & HKDF-SHA256 (RFC 2104, RFC 5869).
void coop_hmac_sha256(const void *key, size_t key_len, const void *msg, size_t msg_len, uint8_t out[32]);
void coop_hkdf_sha256(const void *ikm, size_t ikm_len, const void *salt, size_t salt_len,
                      const void *info, size_t info_len, uint8_t *okm, size_t okm_len);

// ChaCha20-Poly1305 AEAD (RFC 8439).
// seal writes plain_len ciphertext bytes to ct and 16 tag bytes to tag (ct may alias plain).
// open verifies tag in constant time; returns 1 on success, 0 on failure (and zeros plain).
void coop_aead_seal(const uint8_t key[32], const uint8_t nonce[12],
                    const void *aad, size_t aad_len,
                    const void *plain, size_t plain_len,
                    uint8_t *ct, uint8_t tag[16]);
int coop_aead_open(const uint8_t key[32], const uint8_t nonce[12],
                   const void *aad, size_t aad_len,
                   const uint8_t *ct, size_t ct_len,
                   const uint8_t tag[16], uint8_t *plain);

// Four directional keys derived from one ephemeral X25519 exchange.
typedef struct {
    uint8_t c2s_tcp[32], s2c_tcp[32];
    uint8_t c2s_udp[32], s2c_udp[32];
} CoopSessionKeys;

void coop_derive_session_keys(CoopSessionKeys *out, const uint8_t shared[32],
                              const uint8_t srv_pk[32], const uint8_t cli_pk[32], uint8_t tag_byte);

// Transcript-bound password key and proof:
// pw_key = SHA256("totk-coop-pw-v13:" || password) (all-zero when password is empty).
// proof  = HMAC-SHA256(pw_key, "totk-coop-auth-v13" || srv_pk || cli_pk || id)[0..15].
int coop_password_key(const char *password, uint8_t out[32]);   // 1 if password is set, 0 if empty
void coop_password_proof(const uint8_t pw_key[32], const uint8_t srv_pk[32],
                         const uint8_t cli_pk[32], uint8_t id, uint8_t out[COOP_PW_PROOF_BYTES]);

// Framed encrypted TCP record stream.
// Record wire format: uint16_t plain_len (LE, 1..COOP_CRYPT_CHUNK) | ciphertext (plain_len) | tag (16).
// AAD is the 2-byte length header; nonce is 0(4) || seq(8 LE).
typedef struct {
    int active;
    uint8_t tx_key[32], rx_key[32];
    uint64_t tx_seq, rx_seq;
    uint8_t rx_buf[COOP_CRYPT_REC_MAX];
    size_t rx_have;
} CoopStream;

void coop_stream_reset(CoopStream *st);
void coop_stream_init(CoopStream *st, const uint8_t tx_key[32], const uint8_t rx_key[32]);

// Worst-case encoded size for plain_len bytes of plaintext.
static inline size_t coop_stream_bound(size_t plain_len) {
    size_t chunks = (plain_len + COOP_CRYPT_CHUNK - 1) / COOP_CRYPT_CHUNK;
    if (!chunks) chunks = 1;
    return plain_len + chunks * (COOP_CRYPT_HDR + COOP_CRYPT_TAG);
}

// Encrypts plain[0..plain_len) into one or more framed records in out[0..out_cap).
// Returns bytes written to out, or 0 on error (overflow/inactive/nonce exhaustion).
size_t coop_stream_seal(CoopStream *st, const void *plain, size_t plain_len, char *out, size_t out_cap);

// Feeds ciphertext bytes raw[0..raw_len) and appends decrypted plaintext to plain_out[*plain_have..plain_cap).
// Consumes up to raw_len bytes and writes *raw_used (may be < raw_len if plain_out fills up).
// Returns 1 on success, 0 on authentication failure or malformed record length.
int coop_stream_open(CoopStream *st, const char *raw, size_t raw_len, size_t *raw_used,
                     char *plain_out, size_t plain_cap, size_t *plain_have);

#ifdef __cplusplus
}
#endif
