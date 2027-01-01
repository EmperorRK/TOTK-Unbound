// Threads, processors and interruption on macOS (platform.h, "threads"). A thread's id is the number of its Mach port, which is
// what every question about it goes to.
#include "plat_darwin.h"
#include <mach/mach.h>
#include <mach/thread_policy.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "plat_signal_stack.h"

// ---- start and end. The record belongs to the thread and to whoever holds the PlatThread; the second to let go frees
// it, so a detach may come before the thread has read it or after it has ended.
struct PlatThread {
    pthread_t thread;
    PlatThreadFn fn;
    void *arg;
    PlatEvent over;            // its function has returned
    volatile int32_t holders;
    char name[64];
};

static void let_go(PlatThread *t) {
    if (plat_dec32(&t->holders) == 0) free(t);
}

static void *thread_run(void *p) {
    PlatThread *t = p;
    if (t->name[0]) pthread_setname_np(t->name);
    void *signal_stack = signal_stack_add();
    t->fn(t->arg);
    signal_stack_drop(signal_stack);
    plat_event_set(&t->over);
    let_go(t);
    return NULL;
}

PlatThread *plat_thread_new_ex(PlatThreadFn fn, void *arg, const char *name, size_t stack) {
    PlatThread *t = malloc(sizeof *t);
    if (!t) return NULL;
    *t = (PlatThread){.fn = fn, .arg = arg, .holders = 2};
    plat_event_init(&t->over, 1, 0);
    if (name) snprintf(t->name, sizeof t->name, "%s", name);
    size_t page = (size_t)getpagesize();
    pthread_attr_t with;
    pthread_attr_init(&with);
    pthread_attr_setstacksize(&with, ((stack ? stack : PLAT_STACK_DEFAULT) + page - 1) / page * page);   // costs memory only as used
    int failed = pthread_create(&t->thread, &with, thread_run, t);
    pthread_attr_destroy(&with);
    if (failed) {
        free(t);
        return NULL;
    }
    return t;
}

void plat_thread_detach(PlatThread *t) {
    pthread_detach(t->thread);
    let_go(t);
}

void plat_thread_join(PlatThread *t) {
    pthread_join(t->thread, NULL);
    let_go(t);
}

int plat_thread_join_ns(PlatThread *t, uint64_t ns) {
    if (!plat_event_wait_ns(&t->over, ns)) return 0;
    plat_thread_join(t);   // it has nothing left to do but end
    return 1;
}

// Never inlined: a fiber may go on on another thread, and a caller holding on to this variable's address would read the old
// thread's.
__attribute__((noinline)) uint32_t plat_thread_id(void) {
    static __thread uint32_t id;
    if (!id) id = pthread_mach_thread_np(pthread_self());
    return id;
}

void plat_yield(void) { sched_yield(); }

// ---- priority: Windows' levels as steps above and below the one a program's threads have from the start. Nobody needs a right
// for it. Which cores a thread gets is the system's choice; the lowest levels are the first to get the slow ones.
static const struct { int prio, step; } levels[] = {
    {PLAT_PRIO_IDLE, -20}, {PLAT_PRIO_LOWEST, -4}, {PLAT_PRIO_BELOW_NORMAL, -2}, {PLAT_PRIO_NORMAL, 0},
    {PLAT_PRIO_ABOVE_NORMAL, 2}, {PLAT_PRIO_HIGHEST, 6}, {PLAT_PRIO_TIME_CRITICAL, 15}};
enum { LEVELS = sizeof levels / sizeof *levels };

static void set_level(mach_port_t thread, int prio) {
    int i = 0;
    while (i < LEVELS - 1 && levels[i].prio < prio) i++;
    thread_precedence_policy_data_t want = {.importance = levels[i].step};
    thread_policy_set(thread, THREAD_PRECEDENCE_POLICY, (thread_policy_t)&want, THREAD_PRECEDENCE_POLICY_COUNT);
}

void plat_thread_priority(int prio) { set_level(plat_thread_id(), prio); }
void plat_thread_set_priority(PlatThread *t, int prio) { set_level(pthread_mach_thread_np(t->thread), prio); }

int plat_thread_priority_get(void) {
    thread_precedence_policy_data_t is;
    mach_msg_type_number_t n = THREAD_PRECEDENCE_POLICY_COUNT;
    boolean_t the_default = FALSE;
    if (thread_policy_get(plat_thread_id(), THREAD_PRECEDENCE_POLICY, (thread_policy_t)&is, &n, &the_default)) return PLAT_PRIO_NORMAL;
    int i = 0;
    while (i < LEVELS - 1 && levels[i].step < is.importance) i++;
    return levels[i].prio;
}

// ---- processor time: the system's account of the thread, in ns
uint64_t plat_thread_cpu_ns(uint32_t tid) {
    thread_extended_info_data_t info;
    mach_msg_type_number_t n = THREAD_EXTENDED_INFO_COUNT;
    return thread_info(tid, THREAD_EXTENDED_INFO, (thread_info_t)&info, &n) ? 0 : info.pth_user_time + info.pth_system_time;
}

uint64_t plat_thread_cycles(uint32_t tid) { return plat_thread_cpu_ns(tid); }
void plat_thread_cycles_forget(uint32_t tid) { (void)tid; }

// ---- processors. Apple silicon runs one thread per core, and no program may choose among them.
uint32_t plat_cpu_count(void) { return (uint32_t)plat_darwin_number("hw.logicalcpu", 1); }
uint32_t plat_cpu_usable(void) { return plat_cpu_count(); }

int plat_cpu_cores(uint64_t *all, uint64_t *first) {
    uint32_t n = plat_cpu_count();
    *all = *first = n < 64 ? (1ull << n) - 1 : UINT64_MAX;
    return (int)n;
}

uint64_t plat_thread_affinity(PlatThread *t, uint64_t mask) {
    (void)t, (void)mask;
    return 0;
}
int plat_process_affinity(uint64_t mask) {
    (void)mask;
    return 0;
}

int plat_perf_core_setup(char *why, size_t cap) {
    snprintf(why, cap, "macOS chooses by itself, %d of the %u cores are fast ones", (int)plat_darwin_number("hw.perflevel0.logicalcpu", 0), plat_cpu_count());
    return 0;
}

int plat_thread_perf_core(void) { return -1; }

// ---- interruption: the system stops a thread and tells its registers
struct PlatIntr { mach_port_t thread; };

PlatIntr *plat_intr_self(void) {
    PlatIntr *t = malloc(sizeof *t);
    if (t) t->thread = plat_thread_id();
    return t;
}

void plat_intr_free(PlatIntr *t) { free(t); }

// Whether a suspended thread stands. One that was in the system at that moment, for a fault above all, goes on in there for a
// while, and its registers may yet become those of the signal handler. It waits once it is done.
static int stands(mach_port_t thread) {
    enum { LONGEST_NS = 2000000 };
    for (uint64_t end = 0;;) {
        thread_basic_info_data_t info;
        mach_msg_type_number_t n = THREAD_BASIC_INFO_COUNT;
        if (thread_info(thread, THREAD_BASIC_INFO, (thread_info_t)&info, &n)) return 0;
        if (info.run_state == TH_STATE_WAITING || info.run_state == TH_STATE_STOPPED) return 1;
        if (!end) end = plat_deadline_ns(LONGEST_NS);
        else if (plat_now_ns() > end) return 0;
        plat_pause();
    }
}

int plat_intr_stop(PlatIntr *t, uint64_t *rip, uint64_t *rsp) {
    arm_thread_state64_t regs;
    mach_msg_type_number_t n = ARM_THREAD_STATE64_COUNT;
    if (thread_suspend(t->thread)) return 0;
    if (!stands(t->thread) || thread_get_state(t->thread, ARM_THREAD_STATE64, (thread_state_t)&regs, &n)) {
        thread_resume(t->thread);
        return 0;
    }
    *rip = regs.__pc;
    *rsp = regs.__sp;
    return 1;
}

int plat_intr_resume(PlatIntr *t, uint64_t to) {
    arm_thread_state64_t regs;
    mach_msg_type_number_t n = ARM_THREAD_STATE64_COUNT;
    int ok = 1;
    if (to) {
        ok = !thread_get_state(t->thread, ARM_THREAD_STATE64, (thread_state_t)&regs, &n);
        regs.__pc = to;
        ok = ok && !thread_set_state(t->thread, ARM_THREAD_STATE64, (thread_state_t)&regs, ARM_THREAD_STATE64_COUNT);
    }
    thread_resume(t->thread);
    return ok;
}
