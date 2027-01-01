// Stress test of the platform layer's memory: ranges, write watch, guarded reads, the fault hook and the crash report.
// Usage and exit codes as platform_sync_test.c; tests/platform_test.py runs it, also with planted faults.
// With "child <kind>" it crashes in that way and prints the report it gets, for the crash part to read.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "platform.h"

static double secs = 1.0;
static const char *now_running = "start", *self_path;
static volatile int64_t progress;
static volatile int32_t failures, stop;

#define CHECK(ok, ...) do { \
    if (!(ok) && plat_inc32(&failures) <= 20) { printf("FAIL %s: ", now_running); printf(__VA_ARGS__); puts(""); fflush(stdout); } \
} while (0)

static void watchdog(void *arg) {
    (void)arg;
    int64_t seen = -1;
    for (int still = 0;;) {
        plat_sleep_ms(500);
        int64_t p = plat_add64(&progress, 0);
        still = p == seen ? still + 1 : 0;
        seen = p;
        if (still >= 10) {
            printf("HANG %s: no progress for 5 s\n", now_running);
            fflush(stdout);
            plat_exit(3);
        }
    }
}

#ifdef __APPLE__
enum { PAGE = 16384, GROUP = 6 };   // what its processors guard; test_small is about the smaller ones of the interface
static uint64_t next_base = 0x7100000000ull;   // the system keeps 64 to 448 GiB for itself
#else
enum { PAGE = 4096, GROUP = 6 };
static uint64_t next_base = 0x2000000000ull;
#endif
// each part takes its own range
static uint64_t range(uint64_t n, int watch) {
    uint64_t a = next_base;
    next_base += (n + (1ull << 30)) & ~((1ull << 30) - 1);
    int got = plat_mem_reserve(a, n, watch);
#ifdef __APPLE__   // macOS keeps two ranges of 12 GiB at random places from 454 to 512 GiB: the next GiB, then
    while (!got && next_base < 0x8000000000ull) a = next_base, next_base += (n + (1ull << 30)) & ~((1ull << 30) - 1), got = plat_mem_reserve(a, n, watch);
#endif
    CHECK(got, "no reservation at %#llx", (unsigned long long)a);
    return a;
}
static volatile uint64_t *cell(uint64_t a) { return (volatile uint64_t *)(uintptr_t)a; }
static uint64_t rnd(uint64_t *s) { *s ^= *s << 13; *s ^= *s >> 7; *s ^= *s << 17; return *s; }

// Runs fn(0..n-1) on n threads until secs are over, or until the threads end by themselves when they never read stop.
static void crowd(PlatThreadFn fn, int n) {
    PlatThread *t[16];
    plat_xchg32(&stop, 0);
    for (int i = 0; i < n; i++) t[i] = plat_thread_new(fn, (void *)(intptr_t)i, "crowd");
    plat_sleep_ms((uint32_t)(secs * 1000));
    plat_xchg32(&stop, 1);
    for (int i = 0; i < n; i++) plat_thread_join(t[i]);
}

// ---- reserving
static void test_reserve(void) {
    uint64_t end, a = range(1 << 20, 0);
    CHECK(plat_mem_state(a, a + (1 << 20), &end) == PLAT_MEM_RESERVED && end == a + (1 << 20), "a reservation is not reserved");
    CHECK(!plat_mem_reserve(a, 1 << 16, 0), "a taken range was reserved again");
    CHECK(!plat_mem_reserve(a + (1 << 16), 1 << 20, 0), "a half taken range was reserved");
    CHECK(plat_mem_commit(a, PAGE), "no commit");
    *cell(a) = 5;
    CHECK(!plat_mem_reserve(a, 1 << 16, 0) && *cell(a) == 5, "a refused reservation touched the range");
    uint64_t free_at = a + (1 << 24);
    CHECK(plat_mem_state(free_at, free_at + PAGE, &end) == PLAT_MEM_FREE && end == free_at + PAGE, "a free range is not free");
    CHECK(plat_mem_state(a + PAGE, a + 5 * PAGE, &end) == PLAT_MEM_RESERVED && end == a + 5 * PAGE, "the limit is passed");
    unsigned char *m = plat_mem_alloc(1 << 20);
    CHECK(m && !m[0] && !m[(1 << 20) - 1], "plat_mem_alloc is not zero");
    if (m) m[12345] = 1;
    CHECK(m && plat_mem_protect((uint64_t)(uintptr_t)m, 1 << 20, PLAT_PROT_READ) && m[12345] == 1, "cannot be sealed");
    for (int i = 0; m && i < 8; i++) {   // also by its small pages, one of which is opened for a change
        CHECK(plat_mem_protect((uint64_t)(uintptr_t)m + (uint64_t)i * 4096, 4096, PLAT_PROT_RW), "page %d cannot be opened", i);
        m[i * 4096 + 7] = 2;
        CHECK(plat_mem_protect((uint64_t)(uintptr_t)m + (uint64_t)i * 4096, 4096, PLAT_PROT_READ) && m[i * 4096 + 7] == 2, "page %d cannot be closed", i);
    }
    for (size_t align = 1; align <= 4096; align *= 2) {
        void *p = plat_aligned_alloc(100, align);
        CHECK(p && !((uintptr_t)p % align), "not aligned to %zu", align);
        plat_aligned_free(p);
    }
}

// ---- pages: every thread changes its own part of one range and knows what each page must be
enum { OWN = 96 };   // pages a thread owns
static uint64_t pages_at;
static void pages_main(void *arg) {
    int me = (int)(intptr_t)arg;
    uint64_t base = pages_at + (uint64_t)me * OWN * PAGE, s = 77 + (uint64_t)me, fill = 1;
    int is[OWN];
    uint64_t holds[OWN] = {0};
    for (int i = 0; i < OWN; i++) is[i] = PLAT_MEM_RESERVED;
    while (!stop) {
        int from = (int)(rnd(&s) % OWN), n = 1 + (int)(rnd(&s) % (OWN - (uint64_t)from)), op = (int)(rnd(&s) % 6);
        uint64_t a = base + (uint64_t)from * PAGE, len = (uint64_t)n * PAGE;
        if (op == 0 || op == 1) {
            CHECK(plat_mem_commit(a, len), "commit failed");   // on committed pages: opens them and keeps what they hold
            for (int i = from; i < from + n; i++) {
                if (is[i] == PLAT_MEM_RESERVED) holds[i] = 0;
                is[i] = PLAT_PROT_RW;
            }
        } else if (op == 2) {
            CHECK(plat_mem_decommit(a, len), "decommit failed");
            for (int i = from; i < from + n; i++) is[i] = PLAT_MEM_RESERVED;
        } else {
            int prot = op - 3, end = from;   // committed pages only
            while (end < from + n && is[end] != PLAT_MEM_RESERVED) end++;
            if (end == from) continue;
            CHECK(plat_mem_protect(a, (uint64_t)(end - from) * PAGE, prot), "protect failed");
            for (int i = from; i < end; i++) is[i] = prot;
        }
        for (int i = 0; i < OWN; i++) {
            uint64_t v = ~0ull, p = base + (uint64_t)i * PAGE + 8 * (uint64_t)(i % 512);
            int can = plat_mem_read(p, &v, 8);
            CHECK(can == (is[i] >= PLAT_PROT_READ), "page with state %d: readable %d", is[i], can);
            if (can) CHECK(v == holds[i], "page holds %llx, not %llx", (unsigned long long)v, (unsigned long long)holds[i]);
            if (is[i] == PLAT_PROT_RW && rnd(&s) % 3 == 0) *cell(p) = holds[i] = ++fill;
        }
        for (int i = 0; i < OWN;) {
            int j = i;
            uint64_t end;
            while (j < OWN && is[j] == is[i]) j++;
            int got = plat_mem_state(base + (uint64_t)i * PAGE, base + OWN * PAGE, &end);
            CHECK(got == is[i] && end == base + (uint64_t)j * PAGE, "state %d up to page %d, not %d up to %d", got,
                  (int)((end - base) / PAGE), is[i], j);
            if (is[i] == PLAT_PROT_RW) CHECK(plat_mem_readable(base + (uint64_t)i * PAGE, (uint64_t)(j - i) * PAGE), "not readable");
            if (is[i] < PLAT_PROT_READ && i) CHECK(!plat_mem_readable(base + (uint64_t)i * PAGE - 1, 2) || is[i - 1] < PLAT_PROT_READ, "readable");
            i = j;
        }
        plat_inc64(&progress);
    }
}
static void test_pages(void) {
    pages_at = range((uint64_t)GROUP * OWN * PAGE, 0);
    crowd(pages_main, GROUP);
}

#ifdef _WIN32
static void set_error(int e) { SetLastError((DWORD)e); }
static int get_error(void) { return (int)GetLastError(); }
#else
static void set_error(int e) { errno = e; }
static int get_error(void) { return errno; }
#endif

#ifdef __APPLE__
// ---- pages of 4 KiB where the processor guards 16: what is allowed works, what was dropped is gone, neighbours keep what they hold
static uint64_t small_at;
static void small_main(void *arg) {
    enum { SMALL = 4096, MINE = 64 };
    uint64_t me = (uint64_t)(intptr_t)arg, s = 55 + me, holds[MINE] = {0}, fill = 0;
    int is[MINE];
    for (int i = 0; i < MINE; i++) is[i] = PLAT_MEM_RESERVED;
    while (!stop) {   // every GROUPth page is this thread's, so each big page has several owners
        int i = (int)(rnd(&s) % MINE);
        uint64_t a = small_at + ((uint64_t)i * GROUP + me) * SMALL, v, end;
        switch (rnd(&s) % 4) {
        case 0: CHECK(plat_mem_decommit(a, SMALL), "decommit failed"); is[i] = PLAT_MEM_RESERVED, holds[i] = 0; break;
        case 1: if (is[i] >= 0) { CHECK(plat_mem_protect(a, SMALL, PLAT_PROT_READ), "protect failed"); is[i] = PLAT_PROT_READ; } break;
        default: CHECK(plat_mem_commit(a, SMALL), "commit failed"); is[i] = PLAT_PROT_RW;
        }
        CHECK(plat_mem_state(a, a + SMALL, &end) == is[i] && end == a + SMALL, "state %d", is[i]);
        if (is[i] >= PLAT_PROT_READ) CHECK(plat_mem_read(a + 64, &v, 8) && v == holds[i], "holds %llx, not %llx", (unsigned long long)v, (unsigned long long)holds[i]);
        if (is[i] == PLAT_PROT_RW) *cell(a + 64) = holds[i] = ++fill;
        plat_inc64(&progress);
    }
}
static void test_small(void) {
    enum { SMALL = 4096 };
    uint64_t a = range(2 << 20, 0), b = a + (2 << 20) + SMALL;   // small_main reaches 64 * GROUP small pages, 1.5 MiB
    CHECK(plat_mem_reserve(b, 3 * SMALL, 0) && plat_mem_reserve(b + 3 * SMALL, 5 * SMALL, 0) && !plat_mem_reserve(b + 7 * SMALL, SMALL, 0), "neighbours in a page");
    CHECK(plat_mem_commit(b, 8 * SMALL), "no commit over two ranges");
    for (int i = 0; i < 8; i++) *cell(b + (uint64_t)i * SMALL) = (uint64_t)i + 1;
    CHECK(plat_mem_decommit(b + SMALL, 5 * SMALL) && plat_mem_commit(b, 8 * SMALL), "no decommit");
    for (int i = 0; i < 8; i++) {
        uint64_t v = *cell(b + (uint64_t)i * SMALL);
        CHECK(v == (i >= 1 && i < 6 ? 0 : (uint64_t)i + 1), "page %d holds %llu", i, (unsigned long long)v);
    }
    small_at = a;
    crowd(small_main, GROUP);
}
#endif

// ---- the hook: threads count in pages that others keep closing. No count may be lost and no kept error code changed.
enum { COLD = 32 };
static uint64_t cold_at;
static PlatMutex cold_lock = PLAT_MUTEX_INIT;
static volatile int64_t counted, thawed;
static int thaw(uint64_t a) {
    set_error(7);
    if (a < cold_at || a >= cold_at + COLD * PAGE) return 0;
    plat_mutex_lock(&cold_lock);
    plat_mem_protect(a & ~(uint64_t)(PAGE - 1), PAGE, PLAT_PROT_RW);
    plat_mutex_unlock(&cold_lock);
    plat_inc64(&thawed);
    return 1;
}
static void cold_main(void *arg) {
    uint64_t s = 5 + (uint64_t)(intptr_t)arg;
    while (!stop) {
        uint64_t a = cold_at + rnd(&s) % COLD * PAGE;
        if (arg == NULL) {
            plat_mutex_lock(&cold_lock);
            plat_mem_protect(a, PAGE, PLAT_PROT_READ);
            plat_mutex_unlock(&cold_lock);
        } else {
            set_error(1234);
            plat_inc64((volatile int64_t *)cell(a));
            CHECK(get_error() == 1234, "the hook changed the thread's last error");
            plat_inc64(&counted);
        }
        plat_inc64(&progress);
    }
}
static void test_hook(void) {
    cold_at = range(COLD * PAGE, 0);
    CHECK(plat_mem_commit(cold_at, COLD * PAGE), "no commit");
    plat_mem_fault_hook(thaw);
    crowd(cold_main, GROUP);
    int64_t sum = 0;
    for (int i = 0; i < COLD; i++) sum += (int64_t)*cell(cold_at + (uint64_t)i * PAGE);
    CHECK(sum == counted, "%lld counts of %lld are there", (long long)sum, (long long)counted);
    CHECK(thawed > 0, "nothing was thawed");
}

// ---- decommit against a thread that goes on writing. The writer announces each number before it writes it, so a number
// below the last announced one was written before; when the pages were dropped after that, it must not come back.
enum { DROP = 8 };
static uint64_t drop_at;
static volatile uint64_t announced;
static int wait_for_pages(uint64_t a) { return a >= drop_at && a < drop_at + DROP * PAGE ? (plat_yield(), 1) : 0; }
static void drop_main(void *arg) {
    if (arg)
        for (uint64_t n = 1; n; n++) {
            __atomic_store_n(&announced, n, __ATOMIC_SEQ_CST);
            *cell(drop_at + n % DROP * PAGE) = n;
            if (stop && n % 64 == 0) return;
        }
    do {
        CHECK(plat_mem_decommit(drop_at, DROP * PAGE), "decommit failed");
        uint64_t last = __atomic_load_n(&announced, __ATOMIC_SEQ_CST);
        CHECK(plat_mem_commit(drop_at, DROP * PAGE), "commit failed");
        for (int i = 0; i < DROP; i++) {
            uint64_t v = *cell(drop_at + (uint64_t)i * PAGE);
            CHECK(!v || v >= last, "number %llu outlived its page (announced %llu)", (unsigned long long)v, (unsigned long long)last);
        }
        plat_inc64(&progress);
    } while (!stop);
}
static void test_drop(void) {
    drop_at = range(DROP * PAGE, 0);
    CHECK(plat_mem_commit(drop_at, DROP * PAGE), "no commit");
    plat_mem_fault_hook(wait_for_pages);
    crowd(drop_main, 2);
}

// ---- guarded reads beside threads that close, drop and fill the pages
enum { PEEK = 16 };
static uint64_t peek_at;
static volatile int64_t peeked, refused;
static void peek_main(void *arg) {
    int me = (int)(intptr_t)arg;
    uint64_t s = 9 + (uint64_t)me;
    while (!stop) {
        uint64_t page = peek_at + rnd(&s) % PEEK * PAGE;
        if (me < 2) {
            page = peek_at + (rnd(&s) % (PEEK / 2) * 2 + (uint64_t)me) * PAGE;   // each its own pages
            plat_mem_commit(page, PAGE);
            uint64_t v = rnd(&s) % 255 * 0x0101010101010101ull;
            for (int i = 0; i < 512; i++) cell(page)[i] = v;
            switch (rnd(&s) % 3) {
            case 0: plat_mem_decommit(page, PAGE); break;
            case 1: plat_mem_protect(page, PAGE, PLAT_PROT_NONE); break;
            }
        } else {
            uint64_t v[4];
            size_t n = (size_t[]){4, 8, 16, 32}[rnd(&s) % 4];
            uint64_t a = page + rnd(&s) % (PAGE / n) * n;
            memset(v, 0xee, sizeof v);
            int ok = plat_mem_read(a, v, n);
            for (size_t i = 0; ok && i < n / 4; i++) {   // every aligned word of 4 and 8 bytes holds one byte value
                uint32_t w = ((uint32_t *)v)[i];
                CHECK(w == (w & 255) * 0x01010101u, "a word was read in pieces: %08x", w);
                if (n >= 8 && i % 2 == 0) CHECK(w == ((uint32_t *)v)[i + 1], "eight bytes were read in pieces");
            }
            plat_inc64(ok ? &peeked : &refused);
        }
        plat_inc64(&progress);
    }
}
static void test_peek(void) {
    peek_at = range(PEEK * PAGE, 0);
    CHECK(plat_mem_commit(peek_at, 2 * PAGE), "no commit");
    CHECK(plat_mem_protect(peek_at + PAGE, PAGE, PLAT_PROT_NONE), "no protect");
    unsigned char *m = (unsigned char *)(uintptr_t)peek_at, to[96];
    for (int i = 0; i < PAGE; i++) m[i] = (unsigned char)(i * 7 + i / 256);
    for (size_t n = 0; n <= 64; n++)   // every length at every place around the end of what can be read
        for (size_t before = 0; before <= 64; before++) {
            memset(to, 0xee, sizeof to);
            int ok = plat_mem_read(peek_at + PAGE - before, to, n);
            CHECK(n == 0 || ok == (n <= before), "%zu bytes, %zu readable: %d", n, before, ok);
            if (n && ok) CHECK(!memcmp(to, m + PAGE - before, n), "%zu bytes differ", n);
            for (size_t i = n; i < sizeof to; i++) CHECK(to[i] == 0xee, "%zu bytes read, byte %zu written", n, i);
        }
    uint64_t v;
    static const uint64_t bad[] = {0, 8, 0xfff8, 0x00007ffffffff000ull, 0x8000000000000000ull, 0xfffffffffffffff8ull, 0xfffffffffffffffcull};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        CHECK(!plat_mem_read(bad[i], &v, 8), "%#llx was read", (unsigned long long)bad[i]);
        CHECK(!plat_mem_readable(bad[i], 8), "%#llx is called readable", (unsigned long long)bad[i]);
    }
    CHECK(!plat_mem_readable(UINT64_MAX - 3, 8), "a range that wraps round is called readable");
    CHECK(plat_mem_decommit(peek_at, PEEK * PAGE), "no decommit");   // the pattern above is not one byte repeated
    crowd(peek_main, GROUP);
    CHECK(peeked > 0 && refused > 0, "%lld read, %lld refused", (long long)peeked, (long long)refused);
}

// ---- write watch: a thread notes the number of the current scan, writes, and only then ticks the page off with that
// number. A page ticked off before a scan must have been reported by that scan or one since the noted number. Pages
// nobody writes must not be in any.
enum { SEEN = 1024 };
#ifdef __APPLE__
// The interface counts in 4 KiB there as well, and one write is reported for all four pages around it: to this test they are one
static uint64_t written(uint64_t a, uint64_t size, uint64_t *pages, uint64_t max, int reset) {
    enum { PARTS = PAGE / 4096 };
    static uint64_t small[(SEEN + 1) * PARTS];
    uint64_t n = plat_mem_written(a, size, small, max * PARTS, reset);
    if (n == UINT64_MAX) return n;
    CHECK(n % PARTS == 0, "a part of a page is reported");
    for (uint64_t i = 0; i < n; i++) {
        CHECK(small[i] == small[i - i % PARTS] + i % PARTS * 4096, "a page in pieces");
        if (i % PARTS == 0) pages[i / PARTS] = small[i];
    }
    return n / PARTS;
}
#else
#define written plat_mem_written
#endif
static uint64_t seen_at;
static volatile int32_t ticked[SEEN], scan_number = 1;
static void seen_main(void *arg) {
    int me = (int)(intptr_t)arg;
    uint64_t s = 3 + (uint64_t)me, pages[SEEN];
    static int32_t reported[SEEN];   // the last scan that had the page
    while (!stop) {
        if (me) {
            int i = (int)(rnd(&s) % (SEEN / 2)) * 2;
            volatile uint64_t idle = *cell(seen_at + (uint64_t)(i + 1) * PAGE);   // odd pages are only read
            (void)idle;
            int32_t noted = plat_add32(&scan_number, 0);
            cell(seen_at + (uint64_t)i * PAGE)[me] = s;
            plat_xchg32(&ticked[i], noted);
            if (rnd(&s) % 64 == 0) plat_wait_ns(20000);
            continue;
        }
        int32_t due[SEEN], number = plat_inc32(&scan_number);
        for (int i = 0; i < SEEN; i++) due[i] = plat_xchg32(&ticked[i], 0);
        uint64_t n, max = 1 + rnd(&s) % SEEN, last = 0;
        do {   // a short list ends early; the rest comes with the next call
            n = written(seen_at, SEEN * PAGE, pages, max, 1);
            if (n == UINT64_MAX) return;
            CHECK(n <= max, "%llu pages in room for %llu", (unsigned long long)n, (unsigned long long)max);
            for (uint64_t i = 0; i < n; i++) {
                CHECK(pages[i] >= seen_at && pages[i] < seen_at + SEEN * PAGE && pages[i] % PAGE == 0, "not a page of the range");
                CHECK(!i || pages[i] > last, "not in address order");
                last = pages[i];
                CHECK((last - seen_at) / PAGE % 2 == 0, "a page that was only read is called written");
                reported[(last - seen_at) / PAGE % SEEN] = number;
            }
        } while (n == max && !stop);
        for (int i = 0; i < SEEN && !stop; i++) CHECK(!due[i] || reported[i] >= due[i], "a write was not reported");
        plat_inc64(&progress);
    }
}
#ifdef __APPLE__
// A question about some of the small pages in a big one leaves the others to be reported later
static void test_small_watch(void) {
    enum { SMALL = 4096 };
    uint64_t a = range(1 << 20, 1), pages[16];
    CHECK(plat_mem_commit(a, 1 << 20), "no commit");
    *cell(a) = 1;
    CHECK(plat_mem_written(a, SMALL, pages, 16, 1) == 1 && pages[0] == a, "not the page asked about");
    CHECK(plat_mem_written(a, PAGE, pages, 2, 1) == 2 && pages[0] == a + SMALL && pages[1] == a + 2 * SMALL, "not the next two");
    CHECK(plat_mem_written(a, PAGE, pages, 16, 1) == 1 && pages[0] == a + 3 * SMALL, "not the last one");
    CHECK(plat_mem_written(a, PAGE, pages, 16, 1) == 0, "reported after a reset");
    *cell(a + 2 * SMALL) = 1;
    CHECK(plat_mem_written(a, PAGE, pages, 16, 1) == 4, "a write is reported for its big page");
    CHECK(plat_mem_decommit(a + SMALL, SMALL) && plat_mem_commit(a + SMALL, SMALL), "no decommit of a small page");
    CHECK(plat_mem_written(a, PAGE, pages, 16, 1) == 4, "a page that came back is not reported");
    plat_mem_open(a, PAGE);   // for the system to write
    CHECK(plat_mem_written(a, PAGE, pages, 16, 1) == 4, "what the system may have written is not reported");
    plat_mem_keep_open(a, PAGE);
    *cell(a) = 2;
    CHECK(plat_mem_written(a, PAGE, pages, 16, 1) == 4 && plat_mem_written(a, PAGE, pages, 16, 1) == 4, "a page kept open was closed");
    plat_mem_keep_open(0, 0);
    CHECK(plat_mem_written(a, PAGE, pages, 16, 1) == 4 && plat_mem_written(a, PAGE, pages, 16, 1) == 0, "pages stay open for good");
    uint64_t from = 42;
    CHECK(plat_mem_read((uint64_t)(uintptr_t)&from, (void *)(uintptr_t)a, 8) && *cell(a) == 42, "a guarded copy into a watched page failed");
    CHECK(plat_mem_written(a, PAGE, pages, 16, 1) == 4, "a guarded copy is not reported");
    CHECK(plat_mem_decommit(a, PAGE) && plat_mem_commit(a, PAGE) && plat_mem_written(a, PAGE, pages, 16, 1) == 4, "a big page that came back empty is not reported");
    uint64_t b = range(PAGE, 1);   // pages that join an armed big one
    CHECK(plat_mem_commit(b, SMALL) && plat_mem_written(b, PAGE, pages, 16, 1) == 1 && plat_mem_written(b, PAGE, pages, 16, 1) == 0, "one small page");
    CHECK(plat_mem_commit(b + 2 * SMALL, SMALL) && plat_mem_written(b, PAGE, pages, 16, 1) == 1 && pages[0] == b + 2 * SMALL, "a new neighbour is not reported");
}
#endif
#ifdef __APPLE__
// ---- the system writes for us into pages that a scanner closes all the time. No read may be refused, and a copy that is kept
// up to date by the scans alone must end up like the memory. "direct" files come from the disk itself, past its cache.
// A scan is much shorter than a read of 8 MiB from the cache; what comes from the disk lands in between the scans.
enum { MIRRORED = 8 << 20, LITTLE = 2 << 20 };
static uint64_t mirror_at;
static uint8_t *mirror;
static volatile int32_t mirrored;
static uint32_t mirror_size;
static void mirror_main(void *arg) {
    uint64_t *pages = malloc((MIRRORED / 4096 + 1) * sizeof *pages);
    while (pages && !stop) {
        uint64_t n = plat_mem_written(mirror_at, mirror_size, pages, MIRRORED / 4096 + 1, 1);
        for (uint64_t i = 0; i < n && n != UINT64_MAX; i++) memcpy(mirror + (pages[i] - mirror_at), (void *)(uintptr_t)pages[i], 4096);
        plat_inc32(&mirrored);
        if (arg) plat_wait_ns(100000);
    }
    free(pages);
}
static void test_reads(void) {
    char name[2][40];
    PlatFile *f[2];
    uint8_t *all;
    mirror_at = range(MIRRORED, 1);
    mirror = plat_mem_alloc(MIRRORED);
    CHECK(mirror && plat_mem_commit(mirror_at, MIRRORED) && !posix_memalign((void **)&all, PAGE, MIRRORED), "no memory");
    for (int direct = 0; direct < 2; direct++) {
        mirror_size = direct ? LITTLE : MIRRORED;
        for (int k = 0; k < 2; k++) {
            memset(all, 'a' + 2 * direct + k, MIRRORED);
            snprintf(name[k], sizeof name[k], "reads-%u-%d", plat_process_id(), k);
            int fd = open(name[k], O_WRONLY | O_CREAT | O_TRUNC, 0644);
            if (direct) fcntl(fd, F_NOCACHE, 1);
            CHECK(write(fd, all, mirror_size) == (ssize_t)mirror_size && !fsync(fd) && !close(fd), "no file");
            f[k] = direct ? plat_file_open_unbuffered(name[k]) : plat_file_open(name[k]);
            unlink(name[k]);
            CHECK(f[k] != NULL, "not opened");
        }
        stop = 0;
        PlatThread *t = plat_thread_new(mirror_main, direct ? mirror : NULL, "mirror");
        int refused = 0, lost = 0;
        for (uint64_t r = 0, end = plat_now_ns() + (uint64_t)(secs * 5e8); r < 16 || plat_now_ns() < end; r++) {
            if (r & 2) plat_mem_open(mirror_at, mirror_size);   // as the callers do that read into the game's memory
            refused += plat_file_pread(f[r & 1], (void *)(uintptr_t)mirror_at, mirror_size, 0) != mirror_size;
            for (int32_t from = plat_add32(&mirrored, 0); plat_add32(&mirrored, 0) < from + 2;) plat_yield();
            lost += memcmp(mirror, (void *)(uintptr_t)mirror_at, mirror_size) != 0;
            plat_inc64(&progress);
        }
        plat_xchg32(&stop, 1);
        plat_thread_join(t);
        CHECK(!refused, "%d reads beside a scan were refused", refused);
        CHECK(!lost, "%d reads were not reported", lost);
        for (int k = 0; k < 2; k++) plat_file_close(f[k]);
    }
    free(all);
}
#endif
static void test_watch(void) {
    seen_at = range(SEEN * PAGE, 1);
    uint64_t a = seen_at, pages[SEEN];
    CHECK(plat_mem_commit(a, SEEN * PAGE), "no commit");
    if (written(a, SEEN * PAGE, pages, SEEN, 0) == UINT64_MAX) {
#if defined(_WIN32) || defined(__APPLE__)
        CHECK(0, "writes are not tracked");
#endif
        printf("           (this system does not track writes)\n");
        return;
    }
#define WRITTEN(reset) written(a, SEEN * PAGE, pages, SEEN, reset)
#ifdef __APPLE__
    CHECK(WRITTEN(1) == SEEN, "a page nobody has asked about counts as written");
    uint64_t unwatched = range(1 << 16, 0);
    CHECK(plat_mem_commit(unwatched, PAGE) && written(unwatched, PAGE, pages, SEEN, 0) == UINT64_MAX, "a range is watched unasked");
#endif
    CHECK(WRITTEN(0) == 0, "fresh pages are called written");
    *cell(a + 3 * PAGE) = 1, *cell(a + 9 * PAGE) = 1;
    CHECK(WRITTEN(0) == 2 && pages[0] == a + 3 * PAGE && pages[1] == a + 9 * PAGE, "not the two pages written");
    CHECK(WRITTEN(1) == 2, "a look without reset forgot them");
    CHECK(WRITTEN(1) == 0, "reported after a reset");
    CHECK(plat_mem_protect(a, SEEN * PAGE, PLAT_PROT_READ) && plat_mem_protect(a, SEEN * PAGE, PLAT_PROT_RW), "no protect");
    CHECK(WRITTEN(1) == 0, "a change of access counts as a write");
    *cell(a + 9 * PAGE) = 2;
    CHECK(WRITTEN(1) == 1 && pages[0] == a + 9 * PAGE, "a write after a change of access is lost");
    CHECK(plat_mem_decommit(a, SEEN * PAGE) && plat_mem_commit(a, SEEN * PAGE), "no decommit");
    WRITTEN(1);
    *cell(a + 9 * PAGE) = 3, *cell(a + 11 * PAGE) = 3;
    CHECK(WRITTEN(1) == 2, "a write after a new commit is lost");
    CHECK(plat_mem_decommit(a, SEEN * PAGE) && plat_mem_commit(a, SEEN * PAGE), "no decommit");
    *cell(a + 9 * PAGE) = 3;
    uint64_t n = WRITTEN(1), found = 0;
    for (uint64_t i = 0; i < n; i++) found |= pages[i] == a + 9 * PAGE;
    CHECK(found, "the first write after a new commit is lost");
    CHECK(plat_mem_written(a, 0, pages, SEEN, 1) == 0 && plat_mem_written(a, SEEN * PAGE, pages, 0, 1) == 0, "something of nothing");
    uint64_t plain = range(1 << 16, 0);
    CHECK(plat_mem_commit(plain, PAGE), "no commit");
    for (int i = 1; i < SEEN; i += 2) (void)*cell(a + (uint64_t)i * PAGE);   // the first read of a page may count as a write
#ifndef _WIN32
    CHECK(WRITTEN(0) <= 1, "pages that were only read are called written");   // one was written above
#endif
    WRITTEN(1);
    for (int i = 0; i < SEEN; i += 2) *cell(a + (uint64_t)i * PAGE) = 1;   // as many separate runs as fit
    CHECK(WRITTEN(1) == SEEN / 2, "not every second page");
    crowd(seen_main, GROUP);
}

// ---- how much memory
static void test_amount(void) {
    float used, total, proc;
    double mine, all, limit;
    uint64_t resident, before, after, commit, phys, room, ram;
    plat_mem_info(&used, &total, &proc);
    plat_commit_info(&mine, &all, &limit);
    plat_mem_room(&commit, &phys);
    plat_mem_start_room(&room, &ram);
    CHECK(total > 256 && used > 0 && used < total && proc > 0 && proc < total, "info %f %f %f", used, total, proc);
#ifdef __APPLE__
    CHECK(mine >= 0 && all == -1 && limit == -1, "commit %f %f %f", mine, all, limit);
#else
    CHECK(mine >= 0 && all > 0 && limit > 256, "commit %f %f %f", mine, all, limit);
#endif
    CHECK(phys >> 20 <= (uint64_t)total && phys > 1 << 20 && commit > 1 << 20, "room %llu %llu", (unsigned long long)commit, (unsigned long long)phys);
    CHECK((float)(ram >> 20) == total && room > 1 << 20, "start room %llu %llu", (unsigned long long)room, (unsigned long long)ram);
    plat_process_memory(&resident, &before);
    enum { MORE = 64 << 20 };
    char *m = plat_mem_alloc(MORE);
    for (int i = 0; m && i < MORE; i += PAGE) m[i] = 1;
    plat_process_memory(&resident, &after);
    CHECK(after >= before + (MORE - (4 << 20)) && resident > 1 << 20, "64 MB more, but %llu then %llu", (unsigned long long)before, (unsigned long long)after);
}

// ---- crashes: this program again, as a child that crashes and prints what the hook is given
static void tell(const PlatCrash *c) {
    char line[200];   // the stack may be almost used up; plain output, as the game's log does it
    printf("what=%s; access=%d; addr=%#llx; module=%s; regs=%d;", c->what, c->access, (unsigned long long)c->addr,
           !c->module ? "own" : *c->module ? c->module : "none", c->has_regs);
    printf(" rsp=%d; type=%s; text=%s;", !c->has_regs || c->gpr[PLAT_GPRS == 32 ? 31 : 4] != 0, c->cxx_type ? c->cxx_type : "-", c->cxx_what ? c->cxx_what : "-");
    int own = 0, named = 1;
    for (int i = 0; i < c->nframes; i++) {
        own += !c->frame_module[i];
        named &= c->frame_offset[i] <= c->frames[i];
        snprintf(line, sizeof line, "%s+%llx", c->frame_module[i] ? c->frame_module[i] : "own", (unsigned long long)c->frame_offset[i]);
    }
    uintptr_t start = plat_code_start(c->rip);
    printf(" frames=%s; ownframes=%s; offsets=%d; start=%d;\n", c->nframes ? "some" : "no", own ? "some" : "no", named,
           !start || (start <= c->rip && c->rip - start < 4096));
    fflush(stdout);
    plat_exit(71);
}

static volatile int depth_sink;
static __attribute__((noinline)) int deeper(int n) {
    if (n < 0) return n;
    volatile char room[900];
    room[n % 900] = (char)n;
    depth_sink = n;
    return deeper(n + 1) + room[n % 900];
}
static void deep(void *arg) { depth_sink = deeper((int)(intptr_t)arg); }
static PlatFiber *home;
static void deep_fiber(void *arg) { deep(arg); plat_fiber_switch(home); }
static int decline(uint64_t a) { (void)a; return 0; }
static int take_all(uint64_t a) { (void)a; plat_exit(72); }   // for a read, which it must not be given

static void *system_strlen(void) {
#ifdef _WIN32
    return (void *)GetProcAddress(GetModuleHandleA("ntdll.dll"), "strlen");
#else
    return dlsym(RTLD_DEFAULT, "strlen");
#endif
}

#ifdef _WIN32
// A throw as MSVC's compiler writes it: every offset counts from this image.
static struct { void *vtable, *spare; char name[32]; } type_mine = {0, 0, ".?AVmine@@"}, type_base = {0, 0, ".?AVexception@std@@"};
static struct { uint32_t properties, type, mdisp, pdisp, vdisp, size, copy; } entry_mine, entry_base;
static struct { uint32_t count, entry[2]; } type_list;
static struct { uint32_t attributes, unwind, forward, list; } throw_info;
static uint32_t in_image(const void *p) { return (uint32_t)((uintptr_t)p - (uintptr_t)GetModuleHandleW(NULL)); }
static void throw_mine(int broken) {
    static struct { void *vtable; const char *text; } object = {0, "out of cheese"};
    entry_mine.type = in_image(&type_mine), entry_base.type = in_image(&type_base);
    type_list.count = 2, type_list.entry[0] = in_image(&entry_mine), type_list.entry[1] = in_image(&entry_base);
    throw_info.list = in_image(&type_list);
    if (broken) object.text = (const char *)16, throw_info.list = 0x7ffffff0;
    ULONG_PTR p[4] = {0x19930520, (ULONG_PTR)&object, (ULONG_PTR)&throw_info, (ULONG_PTR)GetModuleHandleW(NULL)};
    RaiseException(0xe06d7363, EXCEPTION_NONCONTINUABLE, 4, p);
}
static LONG CALLBACK catch_it(EXCEPTION_POINTERS *e) {   // as a driver that expects its own faults
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
    e->ContextRecord->Rip = *(DWORD64 *)e->ContextRecord->Rsp;
    e->ContextRecord->Rsp += 8;
    e->ContextRecord->Rax = 77;
    return EXCEPTION_CONTINUE_EXECUTION;
}
#endif

static void give_up(void *arg) { (void)arg; plat_sleep_ms(4000); plat_exit(73); }   // a crash that goes round in circles

#ifdef __aarch64__
#define ILLEGAL "udf #0"
#else
#define ILLEGAL "ud2"
#endif
static int child(const char *kind) {
    int volatile zero = 0;
    size_t (*length)(const char *);
    void *p = system_strlen();
    memcpy(&length, &p, sizeof p);
    plat_crash_hook(tell);
    plat_thread_spawn(give_up, NULL, "give up", 0);
    if (!strcmp(kind, "write")) *(volatile int *)(uintptr_t)0x123450 = 1;
    if (!strcmp(kind, "declined")) plat_mem_fault_hook(decline), *(volatile int *)(uintptr_t)0x123450 = 1;
    if (!strcmp(kind, "read")) plat_mem_fault_hook(take_all), zero = *(volatile int *)(uintptr_t)0x123450;
    if (!strcmp(kind, "jump")) ((void (*volatile)(void))(uintptr_t)zero)();
    if (!strcmp(kind, "divide")) zero = 5 / zero;
    if (!strcmp(kind, "illegal")) __asm__ volatile(ILLEGAL);
    if (!strcmp(kind, "library")) zero = (int)length((const char *)(uintptr_t)0x123450);
    if (!strcmp(kind, "deep")) deep(NULL);
    if (!strcmp(kind, "deep_thread")) plat_thread_join(plat_thread_new_ex(deep, NULL, "deep", 1 << 20));
    if (!strcmp(kind, "deep_fiber")) home = plat_fiber_self(), plat_fiber_switch(plat_fiber_new(1 << 20, deep_fiber, NULL));
#ifdef _WIN32
    if (!strcmp(kind, "abort")) abort();
    if (!strcmp(kind, "parameter")) zero = fclose(NULL);
    if (!strcmp(kind, "heap")) {
        char *a = HeapAlloc(GetProcessHeap(), 0, 100);
        HeapFree(GetProcessHeap(), 0, a);
        HeapFree(GetProcessHeap(), 0, a);
    }
    if (!strcmp(kind, "throw")) throw_mine(0);
    if (!strcmp(kind, "throw_broken")) throw_mine(1);
    if (!strcmp(kind, "raise")) RaiseException(0xe0001234, 0, 0, NULL);
    if (!strcmp(kind, "caught")) {
        AddVectoredExceptionHandler(0, catch_it);
        if (length((const char *)(uintptr_t)0x123450) == 77) puts("went on");
        return 0;
    }
#endif
#ifdef __APPLE__
    if (!strcmp(kind, "misaligned")) {   // on a page that the watch calls open: trying again would never end
        uint64_t a = range(PAGE, 1);
        plat_mem_commit(a, PAGE);
        __asm__ volatile("stlr xzr, [%0]" :: "r"(a + 13) : "memory");
    }
#endif
    printf("still here %d\n", zero);
    return 0;
}

static const struct { const char *kind, *want[6]; } cases[] = {
    {"write", {"what=access violation;", "access=1;", "addr=0x123450;", "module=own;", "regs=1;", "start=1;"}},
    {"declined", {"what=access violation;", "access=1;", "addr=0x123450;", "module=own;"}},
    {"read", {"what=access violation;", "access=0;", "addr=0x123450;", "module=own;", "rsp=1;"}},
    {"jump", {"what=access violation;", "access=8;", "addr=0;", "module=none;"}},
    {"illegal", {"what=illegal instruction;", "access=-1;", "module=own;"}},
#ifdef _WIN32
    {"write", {"frames=some;", "ownframes=some;", "offsets=1;"}},
    {"jump", {"ownframes=some;"}},
    {"divide", {"what=integer division by zero;", "module=own;"}},
    {"library", {"what=access violation;", "access=0;", "addr=0x1234", "module=ntdll.dll;", "ownframes=some;"}},
    {"deep", {"what=stack overflow;", "module=own;"}},
    {"deep_thread", {"what=stack overflow;", "module=own;"}},
    {"deep_fiber", {"what=stack overflow;", "module=own;"}},
    {"abort", {"what=abort;", "regs=0;", "module=own;", "ownframes=some;"}},
    {"parameter", {"what=invalid parameter to a C runtime function;", "ownframes=some;"}},
    {"heap", {"what=heap corruption;", "module=ntdll.dll;"}},
    {"throw", {"what=C++ exception;", "type=.?AVmine@@;", "text=out of cheese;", "ownframes=some;"}},
    {"throw_broken", {"what=C++ exception;", "type=-;", "text=-;"}},
    {"raise", {"what=unhandled exception;", "ownframes=some;"}},
    {"caught", {"went on"}},
#else
#ifdef __APPLE__
    {"write", {"frames=some;", "ownframes=some;", "offsets=1;"}},
    {"jump", {"ownframes=some;"}},
    {"misaligned", {"what=misaligned access;", "access=1;", "module=own;"}},
    {"library", {"what=access violation;", "access=0;", "addr=0x1234", "module=libsystem_platform.dylib;", "ownframes=some;"}},
#else
    {"divide", {"what=arithmetic exception;", "module=own;"}},
    {"library", {"what=access violation;", "access=0;", "addr=0x1234", "module=libc.so.6;"}},
#endif
    {"deep", {"what=access violation;", "access=1;", "module=own;"}},
    {"deep_thread", {"what=access violation;", "access=1;", "module=own;"}},
    {"deep_fiber", {"what=access violation;", "access=1;", "module=own;"}},
#endif
};
static volatile int32_t next_case;
static void crash_main(void *arg) {
    (void)arg;
    for (size_t i; (i = (size_t)plat_xadd32(&next_case, 1)) < sizeof cases / sizeof *cases;) {
        char cmd[1200], out[2000] = "";
#ifdef _WIN32
        snprintf(cmd, sizeof cmd, "\"\"%s\" child %s\"", self_path, cases[i].kind);
        FILE *f = _popen(cmd, "r");
#else
        snprintf(cmd, sizeof cmd, "'%s' child %s", self_path, cases[i].kind);
        FILE *f = popen(cmd, "r");
#endif
        size_t n = f ? fread(out, 1, sizeof out - 1, f) : 0;
        out[n] = 0;
        while (n && (out[n - 1] == '\n' || out[n - 1] == '\r')) out[--n] = 0;
#ifdef _WIN32
        int code = f ? _pclose(f) : -1;
#else
        int code = f ? pclose(f) : -1;
        code = WIFEXITED(code) ? WEXITSTATUS(code) : -WTERMSIG(code);
#endif
        for (int k = 0; k < 6 && cases[i].want[k]; k++)
            CHECK(strstr(out, cases[i].want[k]), "%s: no \"%s\" in \"%s\" (exit %d)", cases[i].kind, cases[i].want[k], out, code);
        CHECK(code == (strcmp(cases[i].kind, "caught") ? 71 : 0), "%s: exit %d", cases[i].kind, code);
        plat_inc64(&progress);
    }
}
static void test_crash(void) {
    PlatThread *t[GROUP];
    for (int i = 0; i < GROUP; i++) t[i] = plat_thread_new(crash_main, NULL, "crash");
    for (int i = 0; i < GROUP; i++) plat_thread_join(t[i]);
}

int main(int argc, char **argv) {
    static const struct { const char *name; void (*fn)(void); } tests[] = {
        {"reserve", test_reserve}, {"amount", test_amount}, {"pages", test_pages}, {"hook", test_hook}, {"drop", test_drop},

#ifdef __APPLE__
        {"small", test_small}, {"small_watch", test_small_watch}, {"reads", test_reads},
#endif
        {"peek", test_peek}, {"watch", test_watch}, {"crash", test_crash}};
    self_path = argv[0];
    if (argc == 3 && !strcmp(argv[1], "child")) return child(argv[2]);
    if (argc > 1) secs = atof(argv[1]);
    plat_thread_spawn(watchdog, NULL, "watchdog", 0);
    for (size_t i = 0; i < sizeof tests / sizeof *tests; i++) {
        if (argc > 2 && strcmp(argv[2], tests[i].name)) continue;
        now_running = tests[i].name;
        int before = failures;
        uint64_t t0 = plat_now_ns();
        tests[i].fn();
        printf("%-10s %s  %.2f s\n", tests[i].name, failures == before ? "ok" : "FAILED", (double)(plat_now_ns() - t0) / 1e9);
        fflush(stdout);
    }
    return failures ? 1 : 0;
}
