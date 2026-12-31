// Unit tests for runtime/coop_crypto.c and runtime/coop_roomcode.h:
// Official test vectors from RFC 7748 (X25519), RFC 8439 (ChaCha20-Poly1305), RFC 5869 (HKDF-SHA256),
// plus CoopStream fragmentation/tamper tests, password proofs, and room-code normalization.
//   clang -O2 -std=gnu2x -Wall -Wextra -Iruntime tests/coop_crypto_test.c runtime/coop_crypto.c runtime/sha256.c runtime/third_party/monocypher/monocypher.c -o t_crypto -lws2_32 -lbcrypt
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "coop_crypto.h"
#include "coop_roomcode.h"

#define CHECK(cond, msg) do { if (!(cond)) { fprintf(stderr, "FAIL (%s:%d): %s\n", __FILE__, __LINE__, msg); return 1; } } while (0)

static void must_hex(const char *hex, uint8_t *out, size_t n) {
    if (!coop_hex_decode(hex, out, n)) {
        fprintf(stderr, "bad test hex: %s\n", hex);
        exit(2);
    }
}

static int test_rfc7748_x25519(void) {
    // RFC 7748 §5.2 Vector 1
    uint8_t k[32], u[32], got[32], want[32];
    must_hex("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4", k, 32);
    must_hex("e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c", u, 32);
    must_hex("c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552", want, 32);
    CHECK(coop_x25519(got, k, u), "rfc7748 v1 non-zero");
    CHECK(memcmp(got, want, 32) == 0, "rfc7748 v1 mismatch");

    // RFC 7748 §5.2 Vector 2
    must_hex("4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d", k, 32);
    must_hex("e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493", u, 32);
    must_hex("95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957", want, 32);
    CHECK(coop_x25519(got, k, u), "rfc7748 v2 non-zero");
    CHECK(memcmp(got, want, 32) == 0, "rfc7748 v2 mismatch");

    // RFC 7748 §5.2 iterative 1000-step vector
    uint8_t ik[32] = {9}, iu[32] = {9}, next[32];
    for (int i = 0; i < 1000; i++) {
        CHECK(coop_x25519(next, ik, iu), "rfc7748 iter");
        memcpy(iu, ik, 32);
        memcpy(ik, next, 32);
    }
    must_hex("684cf59ba83309552800ef566f2f4d3c1c3887c49360e3875f2eb94d99532c51", want, 32);
    CHECK(memcmp(ik, want, 32) == 0, "rfc7748 1000-iter mismatch");

    // RFC 7748 §6.1 Alice/Bob Diffie-Hellman
    uint8_t a_sk[32], a_pk[32], b_sk[32], b_pk[32], s1[32], s2[32];
    must_hex("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a", a_sk, 32);
    must_hex("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb", b_sk, 32);
    coop_x25519_public(a_pk, a_sk);
    coop_x25519_public(b_pk, b_sk);
    must_hex("8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a", want, 32);
    CHECK(memcmp(a_pk, want, 32) == 0, "rfc7748 alice pub");
    must_hex("de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f", want, 32);
    CHECK(memcmp(b_pk, want, 32) == 0, "rfc7748 bob pub");
    CHECK(coop_x25519(s1, a_sk, b_pk) && coop_x25519(s2, b_sk, a_pk), "rfc7748 dh");
    must_hex("4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742", want, 32);
    CHECK(memcmp(s1, want, 32) == 0 && memcmp(s2, want, 32) == 0, "rfc7748 shared secret");

    // Low-order point must be rejected (returns 0).
    uint8_t zero_pt[32] = {0};
    CHECK(!coop_x25519(got, a_sk, zero_pt), "low-order point must fail");

    // Random keypair round-trip
    CHECK(coop_x25519_keypair(a_sk, a_pk) && coop_x25519_keypair(b_sk, b_pk), "random keypair");
    CHECK(coop_x25519(s1, a_sk, b_pk) && coop_x25519(s2, b_sk, a_pk), "random dh");
    CHECK(memcmp(s1, s2, 32) == 0, "random dh agree");
    return 0;
}

static int test_rfc8439_aead(void) {
    // RFC 8439 §2.8.2 AEAD_CHACHA20_POLY1305 Test Vector
    uint8_t key[32], nonce[12], aad[12], want_ct[114], want_tag[16];
    const char *plain = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
    must_hex("808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f", key, 32);
    must_hex("070000004041424344454647", nonce, 12);
    must_hex("50515253c0c1c2c3c4c5c6c7", aad, 12);
    must_hex(
        "d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d6"
        "3dbea45e8ca9671282fafb69da92728b1a71de0a9e060b2905d6a5b67ecd3b36"
        "92ddbd7f2d778b8c9803aee328091b58fab324e4fad675945585808b4831d7bc"
        "3ff4def08e4b7a9de576d26586cec64b6116", want_ct, 114);
    must_hex("1ae10b594f09e26a7e902ecbd0600691", want_tag, 16);

    uint8_t ct[114], tag[16], dec[114];
    coop_aead_seal(key, nonce, aad, sizeof aad, plain, 114, ct, tag);
    CHECK(memcmp(ct, want_ct, 114) == 0, "rfc8439 ct mismatch");
    CHECK(memcmp(tag, want_tag, 16) == 0, "rfc8439 tag mismatch");
    CHECK(coop_aead_open(key, nonce, aad, sizeof aad, ct, 114, tag, dec), "rfc8439 open");
    CHECK(memcmp(dec, plain, 114) == 0, "rfc8439 plaintext mismatch");

    // Tampering with ciphertext, tag, aad, or nonce must fail and wipe output.
    ct[50] ^= 1;
    CHECK(!coop_aead_open(key, nonce, aad, sizeof aad, ct, 114, tag, dec), "tampered ct must fail");
    CHECK(dec[0] == 0 && dec[50] == 0, "failed open must zero output");
    ct[50] ^= 1;

    tag[15] ^= 0x80;
    CHECK(!coop_aead_open(key, nonce, aad, sizeof aad, ct, 114, tag, dec), "tampered tag must fail");
    tag[15] ^= 0x80;

    aad[0] ^= 1;
    CHECK(!coop_aead_open(key, nonce, aad, sizeof aad, ct, 114, tag, dec), "tampered aad must fail");
    aad[0] ^= 1;

    nonce[11] ^= 1;
    CHECK(!coop_aead_open(key, nonce, aad, sizeof aad, ct, 114, tag, dec), "tampered nonce must fail");
    return 0;
}

static int test_rfc5869_hkdf(void) {
    // RFC 5869 Appendix A.1 Test Case 1 (SHA-256)
    uint8_t ikm[22], salt[13], info[10], okm[42], want[42];
    must_hex("0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b", ikm, 22);
    must_hex("000102030405060708090a0b0c", salt, 13);
    must_hex("f0f1f2f3f4f5f6f7f8f9", info, 10);
    must_hex("3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf34007208d5b887185865", want, 42);
    coop_hkdf_sha256(ikm, sizeof ikm, salt, sizeof salt, info, sizeof info, okm, sizeof okm);
    CHECK(memcmp(okm, want, 42) == 0, "rfc5869 tc1 mismatch");

    // Test Case 3 (empty salt & info)
    uint8_t want3[42];
    must_hex("8da4e775a563c18f715f802a063c5a31b8a11f5c5ee1879ec3454e5f3c738d2d9d201395faa4b61a96c8", want3, 42);
    coop_hkdf_sha256(ikm, sizeof ikm, NULL, 0, NULL, 0, okm, sizeof okm);
    CHECK(memcmp(okm, want3, 42) == 0, "rfc5869 tc3 mismatch");
    return 0;
}

static int test_stream_and_password(void) {
    uint8_t s_sk[32], s_pk[32], c_sk[32], c_pk[32], sh_s[32], sh_c[32];
    CHECK(coop_x25519_keypair(s_sk, s_pk) && coop_x25519_keypair(c_sk, c_pk), "keypairs");
    CHECK(coop_x25519(sh_s, s_sk, c_pk) && coop_x25519(sh_c, c_sk, s_pk), "shared");
    CoopSessionKeys ks, kc;
    coop_derive_session_keys(&ks, sh_s, s_pk, c_pk, 3);
    coop_derive_session_keys(&kc, sh_c, s_pk, c_pk, 3);
    CHECK(memcmp(&ks, &kc, sizeof ks) == 0, "derived keys agree");
    CHECK(memcmp(ks.c2s_tcp, ks.s2c_tcp, 32) != 0, "directional keys distinct");
    CHECK(memcmp(ks.c2s_tcp, ks.c2s_udp, 32) != 0, "tcp/udp keys distinct");

    // Password proofs bind to password AND handshake transcript.
    uint8_t pw1[32], pw2[32], p1[COOP_PW_PROOF_BYTES], p2[COOP_PW_PROOF_BYTES], p3[COOP_PW_PROOF_BYTES];
    CHECK(coop_password_key("HyruleSecret", pw1) == 1, "pw1");
    CHECK(coop_password_key("WrongSecret", pw2) == 1, "pw2");
    coop_password_proof(pw1, s_pk, c_pk, 3, p1);
    coop_password_proof(pw1, s_pk, c_pk, 3, p2);
    CHECK(coop_ct_eq(p1, p2, sizeof p1), "same pw proof matches");
    coop_password_proof(pw2, s_pk, c_pk, 3, p3);
    CHECK(!coop_ct_eq(p1, p3, sizeof p1), "wrong pw proof differs");
    coop_password_proof(pw1, s_pk, c_pk, 4, p3);
    CHECK(!coop_ct_eq(p1, p3, sizeof p1), "different player id proof differs");

    // Stream multi-chunk + byte-by-byte trickle decryption
    CoopStream tx, rx;
    coop_stream_init(&tx, kc.c2s_tcp, kc.s2c_tcp);
    coop_stream_init(&rx, ks.s2c_tcp, ks.c2s_tcp);

    size_t big = 40000;
    char *msg = malloc(big), *wire = malloc(coop_stream_bound(big)), *dec = malloc(big + 16);
    CHECK(msg && wire && dec, "alloc");
    for (size_t i = 0; i < big; i++) msg[i] = (char)((i * 31 + 7) & 0xff);
    size_t wlen = coop_stream_seal(&tx, msg, big, wire, coop_stream_bound(big));
    CHECK(wlen > big, "sealed");

    // Feed in uneven 37-byte chunks
    size_t have = 0;
    for (size_t off = 0; off < wlen; ) {
        size_t step = wlen - off < 37 ? wlen - off : 37;
        size_t used = 0;
        CHECK(coop_stream_open(&rx, wire + off, step, &used, dec, big, &have), "trickle open");
        CHECK(used == step, "consumed all");
        off += used;
    }
    CHECK(have == big && memcmp(dec, msg, big) == 0, "trickle roundtrip");

    // Tampered record must fail
    char wire2[128], dec2[128];
    size_t w2 = coop_stream_seal(&tx, "hello\n", 6, wire2, sizeof wire2);
    CHECK(w2 > 6, "seal 2");
    wire2[4] ^= 0x20;
    size_t used2 = 0, have2 = 0;
    CHECK(!coop_stream_open(&rx, wire2, w2, &used2, dec2, sizeof dec2, &have2), "tampered stream must fail");

    free(msg); free(wire); free(dec);
    return 0;
}

static int test_room_codes(void) {
    char code[COOP_ROOM_CODE_CAP], norm[COOP_ROOM_CODE_CAP];
    for (int i = 0; i < 64; i++) {
        CHECK(coop_room_code_generate(code), "gen room code");
        CHECK(coop_looks_like_room_code(code), "looks like code");
        CHECK(coop_room_code_normalize(code, norm) && !strcmp(code, norm), "idempotent norm");
    }
    CHECK(coop_room_code_normalize("  hyrule-4829 ", norm) && !strcmp(norm, "HYRULE-4829"), "lower dash");
    CHECK(coop_room_code_normalize("korok 0042", norm) && !strcmp(norm, "KOROK-0042"), "space sep");
    CHECK(coop_room_code_normalize("Zonai1234", norm) && !strcmp(norm, "ZONAI-1234"), "no sep");
    CHECK(!coop_room_code_normalize("HY-1234", norm), "too short word");
    CHECK(!coop_room_code_normalize("HYRULE-123", norm), "3 digits");
    CHECK(!coop_room_code_normalize("HYRULE-12345", norm), "5 digits");
    CHECK(!coop_looks_like_room_code("127.0.0.1"), "ipv4 not code");
    CHECK(!coop_looks_like_room_code("coop.example.com:5578"), "host not code");
    return 0;
}

int main(void) {
    if (test_rfc7748_x25519()) return 1;
    if (test_rfc8439_aead()) return 1;
    if (test_rfc5869_hkdf()) return 1;
    if (test_stream_and_password()) return 1;
    if (test_room_codes()) return 1;
    printf("coop_crypto_test: ok\n");
    return 0;
}
