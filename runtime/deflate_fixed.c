// A small deflate and CRC-32 (deflate_fixed.h).
//
// The stream is one block with the codes RFC 1951 fixes (3.2.6), so nothing has to be counted or sent ahead. Lengths and
// distances follow one rule there: up to a few values have a number each; from then on every doubling of the value is cut
// into equal parts (4 for lengths, 2 for distances), and extra bits say where in the part. slot() is that rule, so no tables
// of first values are needed.
#include "deflate_fixed.h"

#include <string.h>

enum { SHORTEST = 3, LONGEST = 258, REACH = 32768, END = 256 };

// ---- bits, the lowest first
typedef struct { uint8_t *at; uint64_t held; unsigned count; } BitOut;   // fewer than 8 bits are held between two calls

static inline void bits(BitOut *o, uint32_t value, unsigned n) {
    o->held |= (uint64_t)value << o->count;
    for (o->count += n; o->count >= 8; o->count -= 8, o->held >>= 8) *o->at++ = (uint8_t)o->held;
}

// A code goes out with its highest bit first, unlike everything else
static inline void code(BitOut *o, uint32_t value, unsigned n) {
    uint32_t turned = 0;
    for (unsigned i = 0; i < n; i++) turned |= (value >> i & 1) << (n - 1 - i);
    bits(o, turned, n);
}

static inline void symbol(BitOut *o, unsigned s) {   // a byte, END, or 257 and up: a length
    if (s >= 280) code(o, 0xc0 + s - 280, 8);
    else if (s >= 256) code(o, s - 256, 7);
    else if (s >= 144) code(o, 0x190 + s - 144, 9);
    else code(o, 0x30 + s, 8);
}

// Value v, when each doubling has 1 << part_bits parts: the number of its part, and how many extra bits tell its place there
static inline unsigned slot(unsigned v, unsigned part_bits, unsigned *extra) {
    unsigned top = 31 - (unsigned)__builtin_clz(v | 1);
    *extra = top > part_bits ? top - part_bits : 0;
    return (*extra << part_bits) + (v >> *extra);
}

static void copy_of(BitOut *o, size_t length, size_t distance) {
    unsigned extra, v = (unsigned)length - SHORTEST, n = slot(v, 2, &extra);
    if (length == LONGEST) n = 28, extra = 0;   // the one exception to the rule
    symbol(o, 257 + n);
    bits(o, v & ((1u << extra) - 1), extra);
    v = (unsigned)distance - 1, n = slot(v, 1, &extra);
    code(o, n, 5);
    bits(o, v & ((1u << extra) - 1), extra);
}

// ---- repeats
static inline uint64_t eight(const uint8_t *p) {
    uint64_t v;
    memcpy(&v, p, 8);
    return v;
}

static size_t same(const uint8_t *a, const uint8_t *b, size_t most) {
    size_t n = 0;
    for (; n + 8 <= most; n += 8) {
        uint64_t differ = eight(a + n) ^ eight(b + n);
        if (differ) return n + ((size_t)__builtin_ctzll(differ) >> 3);
    }
    while (n < most && a[n] == b[n]) n++;
    return n;
}

// last: for a hash of three bytes, the position after the one where they were seen last; 0 never
static inline int32_t *seen(int32_t *last, const uint8_t *p) {
    uint32_t three = p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16;
    return &last[three * 0x9e3779b1u >> (32 - DEFLATE_FIXED_HBITS)];
}

static uint8_t *pack(const uint8_t *src, size_t n, uint8_t *out, int32_t *last) {
    BitOut o = {.at = out};
    memset(last, 0, DEFLATE_FIXED_HEAD_BYTES);
    bits(&o, 1 | 1 << 1, 3);   // the last block, with the fixed codes
    for (size_t at = 0; at < n;) {
        size_t left = n - at, length = 0, distance = 0;
        if (left >= SHORTEST) {
            int32_t *place = seen(last, src + at);
            distance = at + 1 - (size_t)*place;
            if (*place && distance <= REACH) length = same(src + at - distance, src + at, left < LONGEST ? left : LONGEST);
            *place = (int32_t)(at + 1);
        }
        if (length < SHORTEST) {
            symbol(&o, src[at++]);
            continue;
        }
        copy_of(&o, length, distance);
        for (size_t end = at++ + length; at < end; at++)
            if (n - at >= SHORTEST) *seen(last, src + at) = (int32_t)(at + 1);
    }
    symbol(&o, END);
    bits(&o, 0, 7);   // fills the last byte
    return o.at;
}

size_t deflate_fixed(const uint8_t *src, size_t n, uint8_t *out, int32_t *head) { return (size_t)(pack(src, n, out, head) - out); }

// ---- the checksums
static uint32_t adler32(const uint8_t *p, size_t n) {
    enum { PRIME = 65521, SAFE = 5552 };   // so many bytes can be added up before the sums pass 32 bits
    uint32_t sum = 1, sums = 0;
    while (n) {
        size_t part = n < SAFE ? n : SAFE;
        n -= part;
        while (part--) sums += sum += *p++;
        sum %= PRIME, sums %= PRIME;
    }
    return sums << 16 | sum;
}

size_t zlib_fixed(const uint8_t *src, size_t n, uint8_t *out, int32_t *head) {
    out[0] = 0x78, out[1] = 0x01;   // deflate with a window of 32 KiB, packed for speed
    uint8_t *end = pack(src, n, out + 2, head);
    uint32_t check = adler32(src, n);
    for (int shift = 24; shift >= 0; shift -= 8) *end++ = (uint8_t)(check >> shift);
    return (size_t)(end - out);
}

// The remainder after n more bytes of message, taken eight at a time: crc_of[k][b] is what byte b leaves
// with k bytes still to come behind it. Filled at compile time it would be 8 KiB of numbers here, so the first call does it
static uint32_t crc_of[8][256];
static int crc_ready;

static void crc_fill(void) {   // two threads at once write the same numbers
    for (unsigned b = 0; b < 256; b++) {
        uint32_t left = b;
        for (int k = 0; k < 8; k++) {
            for (int bit = 0; bit < 8; bit++) left = left >> 1 ^ (0xedb88320u & -(left & 1));
            __atomic_store_n(&crc_of[k][b], left, __ATOMIC_RELAXED);
        }
    }
    __atomic_store_n(&crc_ready, 1, __ATOMIC_RELEASE);
}

uint32_t crc32_update(uint32_t crc, const void *bytes, size_t n) {
    if (!__atomic_load_n(&crc_ready, __ATOMIC_ACQUIRE)) crc_fill();
    const uint8_t *p = bytes;
    uint32_t left = ~crc;
    for (; n >= 8; n -= 8, p += 8) {
        uint64_t v = eight(p) ^ left;
        left = 0;
        for (int k = 0; k < 8; k++) left ^= crc_of[7 - k][v >> 8 * k & 255];
    }
    while (n--) left = left >> 8 ^ crc_of[0][(left ^ *p++) & 255];
    return ~left;
}
