// The clock and sleeping on macOS (platform.h, "time"). The clock stands still while the machine sleeps, as the one does that
// the system's waits go by.
#include "plat_darwin.h"
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/task_policy.h>
#include <sched.h>
#include <sys/event.h>
#include <time.h>
#include <unistd.h>

static mach_timebase_info_data_t a_tick(void) {   // ns are ticks * numer / denom
    static mach_timebase_info_data_t known;       // any thread that finds 0 works out the same
    mach_timebase_info_data_t t = known;
    if (!t.denom) {
        mach_timebase_info(&t);
        known = t;
    }
    return t;
}

uint64_t plat_darwin_ticks(uint64_t ns) {
    mach_timebase_info_data_t t = a_tick();
    unsigned __int128 ticks = ((unsigned __int128)ns * t.denom + t.numer - 1) / t.numer;
    return ticks < UINT64_MAX ? (uint64_t)ticks : UINT64_MAX;
}

uint64_t plat_now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
uint64_t plat_counter(void) { return mach_absolute_time(); }
uint64_t plat_counter_hz(void) {
    mach_timebase_info_data_t t = a_tick();
    return 1000000000ull * t.denom / t.numer;
}

// The system lets waits end late to wake up less often, by how much the program's tier says.
void plat_timer_1ms(void) {
    struct task_qos_policy tier = {.task_latency_qos_tier = LATENCY_QOS_TIER_0, .task_throughput_qos_tier = THROUGHPUT_QOS_TIER_0};
    task_policy_set(mach_task_self(), TASK_BASE_QOS_POLICY, (task_policy_t)&tier, TASK_QOS_POLICY_COUNT);
}

int plat_power_full(void) { return -1; }

// Whatever the tier, mach_wait_until ends up to half the wait later than asked, so as to wake up for several things at once. Only
// a timer that is called critical ends within some 20 us. It hangs on a queue of its own, which costs less than a microsecond.
static void sleep_until(uint64_t end) {
    uint64_t ticks = plat_darwin_ticks(end);
    while (plat_now_ns() < end) {   // a signal may end it
        struct kevent64_s timer;
        int queue = kqueue();
        EV_SET64(&timer, 1, EVFILT_TIMER, EV_ADD | EV_ONESHOT, NOTE_ABSOLUTE | NOTE_MACHTIME | NOTE_CRITICAL, (int64_t)(ticks < INT64_MAX ? ticks : INT64_MAX), 0, 0, 0);
        if (queue < 0 || kevent64(queue, &timer, 1, &timer, 1, 0, NULL) < 0 || timer.flags & EV_ERROR) mach_wait_until(ticks);
        if (queue >= 0) close(queue);
    }
}

void plat_wait_ns(uint64_t ns) { sleep_until(plat_deadline_ns(ns)); }
void plat_sleep_ms(uint32_t ms) { plat_wait_ns(ms * 1000000ull); }

// The wake-up's lateness is kept out of the result: the sleep ends EARLY ns short and the rest passes on the clock.
void plat_sleep_ns(uint64_t ns) {
    enum { EARLY = 100000 };
    uint64_t end = plat_deadline_ns(ns);
    if (ns > EARLY) sleep_until(end - EARLY);
    while (plat_now_ns() < end) plat_pause();
}

// ---- the wall clock
uint64_t plat_unix_time_ns(void) { return clock_gettime_nsec_np(CLOCK_REALTIME); }

// The range that Windows' C library converts (plat_time_linux.c)
static int in_range(int64_t unix_s) { return unix_s >= 0 && unix_s <= 32535215999; }

int plat_localtime(int64_t unix_s, struct tm *out) { return in_range(unix_s) && localtime_r(&(time_t){unix_s}, out); }
int plat_gmtime(int64_t unix_s, struct tm *out) { return in_range(unix_s) && gmtime_r(&(time_t){unix_s}, out); }
void plat_local_time(struct tm *out) { plat_localtime((int64_t)(plat_unix_time_ns() / 1000000000u), out); }

long plat_tz_west(void) {
    tzset();
    return timezone;
}
