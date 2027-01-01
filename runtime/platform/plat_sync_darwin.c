// Locks and condition variables on macOS (platform.h, "locks"), on the system's wait for a number in memory to change
// (os_sync_wait_on_address, macOS 14.4).
#include "plat_darwin.h"
#include <os/os_sync_wait_on_address.h>

// ---- the lock: one 32-bit word, 0 when free. It works as the one in plat_sync_linux.c, where the rules are written down, but
// the system cannot tell sleeping writers from sleeping readers here. So a release wakes one sleeper only while none but
// writers can be asleep, and else all of them; who still has to wait goes back to sleep.
#define WRITER 0x80000000u
#define WRITERS_WAIT 0x40000000u
#define READERS_WAIT 0x20000000u
#define READERS 0x1fffffffu   // the count of readers inside
enum { SPINS = 64 };          // looks at a taken lock before sleeping

static uint32_t *word(void *storage) { return storage; }

static int wait_while(uint32_t *w, uint32_t value) { return os_sync_wait_on_address(w, value, sizeof *w, OS_SYNC_WAIT_ON_ADDRESS_NONE); }

static void wake(uint32_t *w, int all) {
    int e = errno;
    if (all) os_sync_wake_by_address_all(w, sizeof *w, OS_SYNC_WAKE_BY_ADDRESS_NONE);
    else os_sync_wake_by_address_any(w, sizeof *w, OS_SYNC_WAKE_BY_ADDRESS_NONE);
    errno = e;
}

// Takes the lock by adding take to the word as soon as none of the bits in blocked are set.
static __attribute__((noinline)) void lock_slow(uint32_t *w, uint32_t blocked, uint32_t take, uint32_t waiting) {
    int e = errno, spins = 0;
    uint32_t slept = 0;
    for (;;) {
        uint32_t s = __atomic_load_n(w, __ATOMIC_RELAXED);
        if (!(s & blocked)) {
            if (__atomic_compare_exchange_n(w, &s, (s + take) | slept, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) break;
        } else if (spins < SPINS) {
            spins++;
            plat_pause();
        } else if ((s & waiting) || __atomic_compare_exchange_n(w, &s, s | waiting, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
            wait_while(w, s | waiting);
            slept = waiting & WRITERS_WAIT;
            spins = 0;
        }
    }
    errno = e;
}

static int lock_try(uint32_t *w, uint32_t blocked, uint32_t take) {
    uint32_t s = __atomic_load_n(w, __ATOMIC_RELAXED);
    while (!(s & blocked))
        if (__atomic_compare_exchange_n(w, &s, s + take, 1, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return 1;
    return 0;
}

void plat_mutex_init(PlatMutex *m) { m->p = NULL; }

int plat_mutex_trylock(PlatMutex *m) { return lock_try(word(m), WRITER | READERS, WRITER); }
int plat_mutex_trylock_shared(PlatMutex *m) { return lock_try(word(m), WRITER | WRITERS_WAIT, 1); }

void plat_mutex_lock(PlatMutex *m) {
    if (!plat_mutex_trylock(m)) lock_slow(word(m), WRITER | READERS, WRITER, WRITERS_WAIT);
}

void plat_mutex_lock_shared(PlatMutex *m) {
    if (!plat_mutex_trylock_shared(m)) lock_slow(word(m), WRITER | WRITERS_WAIT, 1, READERS_WAIT);
}

void plat_mutex_unlock(PlatMutex *m) {
    uint32_t had = __atomic_exchange_n(word(m), 0, __ATOMIC_RELEASE);
    if (had & (WRITERS_WAIT | READERS_WAIT)) wake(word(m), had & READERS_WAIT);
}

void plat_mutex_unlock_shared(PlatMutex *m) {
    uint32_t left = __atomic_sub_fetch(word(m), 1, __ATOMIC_RELEASE);
    if (!(left & READERS) && (left & WRITERS_WAIT)) wake(word(m), left & READERS_WAIT);
}

// ---- the condition variable: a count of its signals, as in plat_sync_linux.c
void plat_cond_init(PlatCond *c) { c->p = NULL; }

void plat_cond_wait(PlatCond *c, PlatMutex *m) {
    uint32_t seen = __atomic_load_n(word(c), __ATOMIC_RELAXED);
    plat_mutex_unlock(m);
    wait_while(word(c), seen);
    plat_mutex_lock(m);
}

// The system ends such a wait late on purpose, by a quarter of it up to 2 ms, and nothing forbids it that. So each asks for an
// end that is early enough even then, and waits for the rest again, until that is too short to matter.
int plat_cond_wait_ns(PlatCond *c, PlatMutex *m, uint64_t ns) {
    enum { MOST_LATE = 2000000, SHORT = 50000 };
    uint64_t end = plat_deadline_ns(ns);
    uint32_t seen = __atomic_load_n(word(c), __ATOMIC_RELAXED);
    plat_mutex_unlock(m);
    int late;
    do {
        uint64_t now = plat_now_ns(), left = end > now ? end - now : 0, early = left <= SHORT ? 0 : left / 5 < MOST_LATE ? left / 5 : MOST_LATE;
        late = !left || (os_sync_wait_on_address_with_deadline(word(c), seen, sizeof seen, OS_SYNC_WAIT_ON_ADDRESS_NONE, OS_CLOCK_MACH_ABSOLUTE_TIME,
                                                               plat_darwin_ticks(end - early)) < 0 && errno == ETIMEDOUT);
    } while (late && plat_now_ns() < end);
    plat_mutex_lock(m);
    return !late;
}

static void cond_wake(PlatCond *c, int all) {
    __atomic_fetch_add(word(c), 1, __ATOMIC_RELEASE);
    wake(word(c), all);
}

void plat_cond_signal(PlatCond *c) { cond_wake(c, 0); }
void plat_cond_broadcast(PlatCond *c) { cond_wake(c, 1); }
