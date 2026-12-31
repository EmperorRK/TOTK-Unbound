// Fuzz test for co-op wire readers: datagrams (coop_fast.h), outbound queue (coop_outq.h),
// pose/looks parser (coop_pose.c), and server world state (coop_world.c).
//   clang -std=gnu2x -Wall -Wextra -O1 -fsanitize=undefined -fsanitize-trap=undefined -Iruntime \
//     tests/coop_fuzz_test.c runtime/coop_{pose,world,crypto}.c runtime/sha256.c \
//     runtime/third_party/monocypher/monocypher.c -lbcrypt -o fuzz && ./fuzz      (on Linux without -lbcrypt)
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "coop_fast.h"
#include "coop_outq.h"
#include "coop_pose.h"
#include "coop_world.h"

static uint64_t rng_state = 0x9e3779b97f4a7c15ull;
static uint32_t rnd32(void) {
    uint64_t x = rng_state;
    x ^= x >> 12; x ^= x << 25; x ^= x >> 27;
    rng_state = x;
    return (uint32_t)((x * 0x2545f4914f6cdd1dull) >> 32);
}

static void quiet_log(const char *fmt, ...) { (void)fmt; }

static void fuzz_fast(void) {
    CoopFast f;
    uint64_t key = 0x1122334455667788ull;
    static const uint8_t lock[32] = {7};
    coop_fast_open(&f, key, 2, lock, lock, 1.0);
    int read = 0;
    char pkt[COOP_FAST_MOST + 16];
    char out[COOP_FAST_LINE + 1];
    for (int i = 0; i < 40000; i++) {
        size_t n = rnd32() % (COOP_FAST_MOST + 8);
        for (size_t j = 0; j < n; j++) pkt[j] = (char)(rnd32() & 0xff);
        if (i % 3 == 0 && n >= COOP_FAST_HEAD + COOP_FAST_TAG && n <= COOP_FAST_MOST) {
            memcpy(pkt, "tkf2", 4);
            pkt[4] = (char)(rnd32() % 4);
            pkt[5] = (char)(rnd32() % 8 ? 2 : rnd32() % 12);
            pkt[6] = (char)((rnd32() % 5) << 4 | (rnd32() % 5));
            coop_fast_u32_(pkt + 8, rnd32() % 8 ? f.replay_max + 1 : rnd32() % 100000);
            coop_fast_u32_(pkt + 12, (uint32_t)key);
            coop_fast_u32_(pkt + 16, (uint32_t)(key >> 32));
            if (n > COOP_FAST_HEAD && (i & 1)) pkt[COOP_FAST_HEAD] = (i & 2) ? '@' : 'P';
            if (n > COOP_FAST_HEAD + 2 && (i & 1)) pkt[COOP_FAST_HEAD + 1] = (i & 2) ? '2' : '\t', pkt[COOP_FAST_HEAD + 2] = '2';
            size_t m = n - COOP_FAST_HEAD - COOP_FAST_TAG;   // locked as a player would: else nothing gets past the lock
            if (m) pkt[COOP_FAST_HEAD + m - 1] = '\n';
            uint8_t nonce[12], body[COOP_FAST_BODY];
            memcpy(body, pkt + COOP_FAST_HEAD, m), coop_fast_nonce_(pkt, nonce);
            coop_aead_seal(lock, nonce, pkt, COOP_FAST_HEAD, body, m, (uint8_t *)pkt + COOP_FAST_HEAD, (uint8_t *)pkt + COOP_FAST_HEAD + m);
        }
        int ours = 0;
        size_t got = coop_fast_take(&f, pkt, n, 1.0 + i * 0.001, out, &ours);
        if (got > COOP_FAST_LINE) abort();
        read += ours;
    }
    if (read < 5000) abort();
}

static void fuzz_outq(void) {
    CoopOutq q = {0};
    if (!coop_outq_init(&q)) abort();
    char buf[4096], take[COOP_OUTQ_TAKE];
    static const char prefixes[] = {'P', 'W', '@', 'E', 'G', 'y', 'i', '!'};
    for (int i = 0; i < 20000; i++) {
        size_t n = 1 + (rnd32() % 2048);
        buf[0] = prefixes[rnd32() % sizeof prefixes];
        for (size_t j = 1; j + 1 < n; j++) {
            uint32_t r = rnd32();
            buf[j] = (r % 19 == 0) ? '\t' : (r % 37 == 0) ? '\n' : (char)(32 + (r % 95));
        }
        buf[n - 1] = '\n';
        if (!coop_outq_put(&q, buf, n)) coop_outq_reset(&q);
        if (i % 7 == 0) (void)coop_outq_take(&q, take);
    }
    free(q.b); free(q.spare); free(q.pose);
}

static void fuzz_pose(void) {
    Pose p;
    PoseHeard heard;
    CoopLooks l;
    memset(&heard, 0, sizeof heard);
    char line[4096];
    static const char *const edge_poses[] = {
        "P\t1\t0\tNaN\tInf\t-Inf\t0,0,0,0\tAnim:0\t1000",
        "P\t999999\t-1\t1e38\t-1e38\t0\t1e30,1e30,1e30,1e30\t:nan\t-5",
        "P\t1\t10\t0\t0\t0\t0,0,0,1\tRun:1\t1000\tRffffffff\t0\t*!!!!\t1,2,3\t~\t~",
        "P\t1\t10\t0\t0\t0\t0,0,0,1\tRun:1\t1000\t\t\tAAAA\t\t\t\t0,0,0",
        "W\t1\tName\tHead\tUpper\tLower\tChar\tWep|Shd|Bow\tff\t1,2,3,4,5,6,7\tffffff\tff\t1234\t8,9,10\t99",
        "W\t-5\t\t\t\t\t\t\t\t\t\t\t\t\t",
    };
    for (size_t i = 0; i < sizeof edge_poses / sizeof *edge_poses; i++) {
        snprintf(line, sizeof line, "%s", edge_poses[i]);
        memset(&p, 0, sizeof p);
        memset(&l, 0, sizeof l);
        if (*line == 'P') (void)pose_read(line, &p, &heard);
        else (void)looks_read(line, &l);
    }
    for (int i = 0; i < 20000; i++) {
        int is_pose = i & 1;
        size_t n = 2 + (rnd32() % 1024);
        line[0] = is_pose ? 'P' : 'W';
        line[1] = '\t';
        for (size_t j = 2; j < n; j++) {
            uint32_t r = rnd32();
            if (r % 11 == 0) line[j] = '\t';
            else if (r % 13 == 0) line[j] = ',';
            else if (r % 17 == 0) line[j] = '*';
            else line[j] = (char)(32 + (r % 95));
        }
        line[n] = 0;
        memset(&p, 0, sizeof p);
        memset(&l, 0, sizeof l);
        if (is_pose) (void)pose_read(line, &p, &heard);
        else (void)looks_read(line, &l);
    }
}

static void fuzz_world(void) {
    CoopWorld *w = world_open(NULL, (CoopWorldSay){quiet_log, quiet_log});
    if (!w) abort();
    static const char kinds[] = {'G', 'S', 'A', 'M', 'Q', 'D', 'b', 'q', 'X', '?'};
    char line[512];
    for (int i = 0; i < 20000; i++) {
        size_t n = 1 + (rnd32() % 300);
        line[0] = kinds[rnd32() % sizeof kinds];
        for (size_t j = 1; j < n; j++) {
            uint32_t r = rnd32();
            line[j] = (r % 7 == 0) ? ' ' : (char)(33 + (r % 94));
        }
        line[n] = 0;
        CoopText freed = {0};
        (void)world_take(w, line, &freed);
        text_free(&freed);
    }
    world_blood_moon(w, 1);
    CoopText out = {0};
    world_catch_up(w, &out);
    text_free(&out);
}

int main(void) {
    fuzz_fast();
    fuzz_outq();
    fuzz_pose();
    fuzz_world();
    printf("coop_fuzz_test: ok\n");
    return 0;
}
