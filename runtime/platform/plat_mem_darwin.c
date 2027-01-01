// Memory at fixed addresses on macOS (platform.h, "virtual memory").
//
// The processor guards memory in pages of 16 KiB here, the game counts in 4 KiB. What each small page is stands in a map. A big
// page is as open as the most open of its four small ones, so that whatever is allowed works; what is forbidden is only
// noticed when the whole big page forbids it. Nothing that has to be noticed is smaller (mem_pages.c freezes 2 MiB at a time).
#include "plat_darwin.h"
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/sysctl.h>

enum { PAGE = 4096, BIG = 16384 };
static const uint64_t TOP = 1ull << 39;   // reservations lie below
static void *at(uint64_t addr) { return (void *)(uintptr_t)addr; }
static uint64_t big_down(uint64_t addr) { return addr & ~(uint64_t)(BIG - 1); }
static uint64_t big_up(uint64_t addr) { return big_down(addr + BIG - 1); }

// ---- what each small page is, a byte each. The map itself is lazy memory: only what describes our ranges is ever backed.
enum { IS_FREE, IS_RESERVED, IS_COMMITTED };   // from IS_COMMITTED on: IS_COMMITTED + PLAT_PROT_*
static uint8_t *page_map;
static PlatMutex changing = PLAT_MUTEX_INIT;   // neighbours share a big page, so one change at a time

static void set_pages(uint64_t addr, uint64_t n, int is) { memset(page_map + addr / PAGE, is, (addr % PAGE + n + PAGE - 1) / PAGE); }

int plat_mem_state(uint64_t addr, uint64_t limit, uint64_t *end) {
    *end = limit;
    if (!page_map || addr >= TOP) return PLAT_MEM_FREE;
    uint64_t page = addr / PAGE, stop = ((limit < TOP ? limit : TOP) + PAGE - 1) / PAGE;
    const uint8_t is = page_map[page];
    const uint64_t eight = is * 0x0101010101010101ull;
    for (page++; page < stop;) {
        uint64_t v;
        if (page % 8 == 0 && page + 8 <= stop && (memcpy(&v, page_map + page, 8), v == eight)) page += 8;
        else if (page_map[page] == is) page++;
        else break;
    }
    if (page * PAGE < limit) *end = page * PAGE;
    return is == IS_FREE ? PLAT_MEM_FREE : is == IS_RESERVED ? PLAT_MEM_RESERVED : is - IS_COMMITTED;
}

// The four pages of a big one at once
static uint32_t four(uint64_t big) {
    uint32_t v;
    memcpy(&v, page_map + big / PAGE, sizeof v);
    return v;
}
static int any_committed(uint64_t big) { return ((four(big) + 0x7e7e7e7eu) & 0x80808080u) != 0; }   // a byte from IS_COMMITTED on gets its high bit
static int openness(uint64_t big) {
    int most = PLAT_PROT_NONE;
    for (int i = 0; i < BIG / PAGE; i++) {
        int is = page_map[big / PAGE + (uint64_t)i] - IS_COMMITTED;
        if (is > most) most = is;
    }
    return most;
}

// ---- the write watch. The system tells nobody which pages were written, so a big page that was reported is closed for writing
// (armed). The next write to it faults, opens it again (plat_darwin_written), and counts for all four small pages, as the writes
// that follow go unnoticed. A byte for each big page; what is not armed counts as written.
// UNREPORTED is a bit for each small page that an armed one still has to report. A page that is not committed is never
// reported and so keeps its bit for the day it is; decommitting one sets the bits anew.
enum { UNREPORTED = 15, ARMED = 16, WATCHED = 32 };
static uint8_t *watch;
static int kept_open;   // plat_mem_keep_open: how many want nothing to be closed
static uint8_t *watch_of(uint64_t big) { return watch + big / BIG; }

// The protection of a big page: what its small ones allow, without writing while it is armed
static int guard(uint64_t big) {
    int prot = openness(big);
    return prot == PLAT_PROT_RW && *watch_of(big) & ARMED ? PLAT_PROT_READ : prot;
}

static const int protection[] = {[PLAT_PROT_NONE] = PROT_NONE, [PLAT_PROT_READ] = PROT_READ, [PLAT_PROT_RW] = PROT_READ | PROT_WRITE};

// Makes the big pages around a range as open as the map says
static int apply(uint64_t addr, uint64_t n) {
    uint64_t from = big_down(addr), end = big_up(addr + n);
    while (from < end) {
        int prot = guard(from);
        uint64_t to = from + BIG;
        while (to < end && guard(to) == prot) to += BIG;
        if (mprotect(at(from), to - from, protection[prot])) return 0;
        from = to;
    }
    return 1;
}

// ---- ranges. Reserving maps without access; committing opens the pages, which are zeros until they are written.
static int map(uint64_t addr, uint64_t n, int flags) {
    mach_vm_address_t where = addr;
    return mach_vm_map(mach_task_self(), &where, n, 0, VM_FLAGS_FIXED | flags | VM_MAKE_TAG(VM_MEMORY_APPLICATION_SPECIFIC_1), MEMORY_OBJECT_NULL, 0, FALSE,
                       VM_PROT_NONE, VM_PROT_READ | VM_PROT_WRITE, VM_INHERIT_NONE) == KERN_SUCCESS;
}

// The first and the last big page may be there already, for a neighbour
static int reserve(uint64_t addr, uint64_t n) {
    uint64_t from = big_down(addr), end = big_up(addr + n), free_to;
    if (plat_mem_state(addr, addr + n, &free_to) != PLAT_MEM_FREE || free_to != addr + n) return 0;
    if (four(from)) from += BIG;
    if (from < end && four(end - BIG)) end -= BIG;
    if (from < end && !map(from, end - from, 0)) return 0;
    set_pages(addr, n, IS_RESERVED);
    return 1;
}

int plat_mem_reserve(uint64_t addr, uint64_t n, int watched) {
    if (!n || addr >= TOP || n > TOP - addr) return 0;
    plat_mutex_lock(&changing);
    if (!page_map) page_map = plat_mem_alloc(TOP / PAGE), watch = plat_mem_alloc(TOP / BIG);
    int ok = page_map && watch && reserve(addr, n);
    for (uint64_t big = big_down(addr); ok && watched && big < addr + n; big += BIG) *watch_of(big) |= WATCHED;
    plat_mutex_unlock(&changing);
    return ok;
}

// The small pages of a big one within [addr, end) that have to be reported, a bit each
static unsigned to_report(uint64_t big, uint64_t addr, uint64_t end) {
    const uint8_t w = *watch_of(big);
    unsigned some = 0;
    for (unsigned i = 0; i < BIG / PAGE; i++) {
        uint64_t page = big + i * PAGE;
        if (page + PAGE > addr && page < end && page_map[page / PAGE] >= IS_COMMITTED) some |= 1u << i;
    }
    return w & ARMED ? some & w : some;
}

// Closes a run of newly armed pages, before the caller looks at what they hold. Pages that the system would not close must not
// pass for watched, or what is written to them later is lost: they count as written again.
static void close_run(uint64_t from, uint64_t to) {
    if (apply(from, to - from)) return;
    for (uint64_t big = from; big < to; big += BIG) *watch_of(big) &= WATCHED;
    apply(from, to - from);
}

uint64_t plat_mem_written(uint64_t addr, uint64_t n, uint64_t *pages, uint64_t max, int reset) {
    if (!n || !max) return 0;
    if (!watch || addr >= TOP || n > TOP - addr) return UINT64_MAX;
    const uint64_t end = addr + n, clean = (WATCHED | ARMED) * 0x0101010101010101ull;
    uint64_t found = 0, closing = 0;   // closing: the start of the run of newly armed pages before big
    plat_mutex_lock(&changing);
    uint64_t big = big_down(addr);
    if (!(*watch_of(big) & WATCHED) || !(*watch_of(big_down(end - 1)) & WATCHED)) {
        plat_mutex_unlock(&changing);
        return UINT64_MAX;
    }
    while (big < end && found < max) {
        uint64_t eight;
        if (!closing && big / BIG % 8 == 0 && end - big >= 8 * BIG && (memcpy(&eight, watch_of(big), 8), eight == clean)) {
            big += 8 * BIG;
            continue;
        }
        unsigned report = to_report(big, addr, end), told = 0;
        for (unsigned i = 0; i < BIG / PAGE && found < max; i++)
            if (report >> i & 1) pages[found++] = big + i * PAGE, told |= 1u << i;
        uint8_t *w = watch_of(big);
        int armed = (*w & ARMED) != 0, arm = reset && told && !armed && !kept_open;
        if (arm || (reset && told && armed)) *w = (uint8_t)(WATCHED | ARMED | ((*w & ARMED ? *w : UNREPORTED) & UNREPORTED & ~told));
        if (arm && !closing) closing = big;
        if (!arm && closing) close_run(closing, big), closing = 0;
        big += BIG;
    }
    if (closing) close_run(closing, big);
    plat_mutex_unlock(&changing);
    return found;
}

// Opens armed pages. changing held.
static int disarm(uint64_t addr, uint64_t n) {
    int any = 0;
    for (uint64_t big = big_down(addr); big < addr + n; big += BIG) any |= *watch_of(big) & ARMED, *watch_of(big) &= WATCHED;
    return !any || apply(addr, n);
}

// A write faulted. 1: only the watch had closed the page, and it is open now. Another thread may have opened it between the
// fault and here. It is opened all the same: if the system refuses, that is a crash and not a write tried for ever.
int plat_darwin_written(uint64_t addr) {
    if (!watch || addr >= TOP) return 0;
    plat_mutex_lock(&changing);
    uint64_t big = big_down(addr);
    int was = openness(big) == PLAT_PROT_RW && *watch_of(big) & WATCHED;
    if (was) *watch_of(big) = WATCHED, was = apply(big, BIG);
    plat_mutex_unlock(&changing);
    return was;
}

void plat_mem_keep_open(uint64_t addr, uint64_t n) {
    plat_mutex_lock(&changing);
    kept_open += n ? 1 : -1;
    plat_mutex_unlock(&changing);
    plat_mem_open(addr, n);
}

void plat_mem_open(uint64_t addr, uint64_t n) {
    if (!watch || !n || addr >= TOP || n > TOP - addr) return;
    plat_mutex_lock(&changing);
    disarm(addr, n);
    plat_mutex_unlock(&changing);
}

void *plat_mem_alloc(size_t n) {
    void *p = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    return p == MAP_FAILED ? NULL : p;
}

int plat_mem_protect(uint64_t addr, uint64_t n, int prot) {
    uint64_t end;
    if (plat_mem_state(addr, addr + 1, &end) == PLAT_MEM_FREE)   // of plat_mem_alloc, in whole big pages: the system refuses a part of one
        return !mprotect(at(big_down(addr)), big_up(addr + n) - big_down(addr), protection[prot]);
    if (n > TOP - addr) return 0;
    plat_mutex_lock(&changing);
    set_pages(addr, n, IS_COMMITTED + prot);
    int ok = apply(addr, n);
    plat_mutex_unlock(&changing);
    return ok;
}

int plat_mem_commit(uint64_t addr, size_t n) {
    if (!page_map || addr >= TOP || n > TOP - addr) return 0;
    plat_mutex_lock(&changing);
    set_pages(addr, n, IS_COMMITTED + PLAT_PROT_RW);
    int ok = apply(addr, n);
    plat_mutex_unlock(&changing);
    return ok;
}

// Empties part of a big page whose other small pages may still be in use
static int empty_part(uint64_t big, uint64_t from, uint64_t to) {
    if (!any_committed(big)) {
        *watch_of(big) &= WATCHED;
        return map(big, BIG, VM_FLAGS_OVERWRITE);
    }
    if (*watch_of(big) & ARMED) *watch_of(big) |= UNREPORTED;   // for a moment others can write here unnoticed
    if (mprotect(at(big), BIG, PROT_READ | PROT_WRITE)) return 0;
    memset(at(from), 0, to - from);
    return apply(big, BIG);
}

// Whole big pages are replaced by new ones without access in one step: a write that still arrives faults, instead of leaving
// its page for the next commit to find.
int plat_mem_decommit(uint64_t addr, uint64_t n) {
    if (!page_map || addr % PAGE || n % PAGE || addr >= TOP || n > TOP - addr) return 0;
    uint64_t end = addr + n, from = big_up(addr), to = big_down(end);
    plat_mutex_lock(&changing);
    set_pages(addr, n, IS_RESERVED);
    for (uint64_t big = from; big < to; big += BIG) *watch_of(big) &= WATCHED;
    int ok = from >= to || map(from, to - from, VM_FLAGS_OVERWRITE);
    if (addr % BIG) ok &= empty_part(big_down(addr), addr, end < from ? end : from);
    if (end % BIG && (to > addr || !(addr % BIG))) ok &= empty_part(to, to, end);
    plat_mutex_unlock(&changing);
    return ok;
}

int plat_mem_readable(uint64_t addr, uint64_t n) {
    uint64_t last = addr + (n ? n - 1 : 0);
    if (last < addr) return 0;
    for (uint8_t b; addr <= last; addr = (addr | (PAGE - 1)) + 1)
        if (!plat_mem_read(addr, &b, 1) || addr > UINT64_MAX - PAGE) return 0;
    return 1;
}

void *plat_aligned_alloc(size_t size, size_t align) {
    void *p;
    return posix_memalign(&p, align > sizeof p ? align : sizeof p, size) ? NULL : p;
}

void plat_aligned_free(void *p) { free(p); }

// ---- how much there is
static float mb(uint64_t bytes) { return bytes ? (float)(bytes >> 20) : -1; }

uint64_t plat_darwin_number(const char *name, uint64_t none) {
    uint64_t v = 0;
    size_t n = sizeof v;   // a 32-bit one fills the lower half
    return sysctlbyname(name, &v, &n, NULL, 0) ? none : v;
}

// What programs can have without others being swapped out: pages that are free or hold what can be read again.
static uint64_t available(void) {
    vm_statistics64_data_t s;
    mach_msg_type_number_t n = HOST_VM_INFO64_COUNT;
    static mach_port_t host;
    if (!host) host = mach_host_self();
    if (host_statistics64(host, HOST_VM_INFO64, (host_info64_t)&s, &n)) return 0;
    return ((uint64_t)s.free_count + s.external_page_count + s.purgeable_count) * vm_kernel_page_size;
}

void plat_process_memory(uint64_t *resident, uint64_t *private_bytes) {
    task_vm_info_data_t info;
    mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
    int ok = !task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&info, &n);
    *resident = ok ? info.resident_size : 0;
    *private_bytes = ok ? info.phys_footprint : 0;   // what Activity Monitor shows
}

void plat_mem_info(float *used_mb, float *total_mb, float *proc_mb) {
    uint64_t total = plat_darwin_number("hw.memsize", 0), left = available(), resident, private_bytes;
    *total_mb = mb(total);
    *used_mb = total > left && left ? mb(total - left) : -1;
    plat_process_memory(&resident, &private_bytes);
    *proc_mb = mb(private_bytes);
}

static uint64_t swap_left(void) {
    struct xsw_usage swap;
    size_t n = sizeof swap;
    return sysctlbyname("vm.swapusage", &swap, &n, NULL, 0) ? 0 : swap.xsu_avail;
}

void plat_commit_info(double *proc_mb, double *used_mb, double *limit_mb) {   // the system promises without counting
    uint64_t resident, private_bytes;
    plat_process_memory(&resident, &private_bytes);
    *proc_mb = mb(private_bytes);
    *used_mb = *limit_mb = -1;
}

void plat_mem_room(uint64_t *commit_room, uint64_t *phys_room) {
    uint64_t left = available();
    *commit_room = UINT64_MAX;
    *phys_room = left ? left : UINT64_MAX;
}

void plat_mem_start_room(uint64_t *room, uint64_t *ram) {
    uint64_t left = available();
    *ram = plat_darwin_number("hw.memsize", UINT64_MAX);
    *room = left ? left + swap_left() : UINT64_MAX;
}
