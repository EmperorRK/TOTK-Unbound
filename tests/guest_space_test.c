// One start of a program that takes the guest's memory as the game does (guest_space_test.py). Says what it got.
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host.h"
#include "platform/platform.h"

#define GIB (1ull << 30)
int mem_unclaim(uint64_t base, uint64_t size);

// HOLD: something of the host lies in the alias region, in the first start only or in every one
__attribute__((constructor)) static void hold(void) {
    const char *hold = getenv("HOLD");
    if (!hold || (!strcmp(hold, "once") && getenv("TOTK_REEXEC"))) return;
    mach_vm_address_t at = 460 * GIB;
    if (mach_vm_map(mach_task_self(), &at, GIB, 0, VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE | VM_MAKE_TAG(VM_MEMORY_MALLOC_LARGE), 0, 0, 0,
                    VM_PROT_NONE, VM_PROT_ALL, VM_INHERIT_NONE)) abort();
}

// Mappings in a range that are neither closed for good nor made by plat_mem_reserve
static int strangers(uint64_t from, uint64_t end) {
    int n = 0;
    for (mach_vm_address_t at = from;;) {
        mach_vm_size_t size;
        natural_t depth = 0;
        vm_region_submap_info_data_64_t info;
        mach_msg_type_number_t count = VM_REGION_SUBMAP_INFO_COUNT_64;
        if (mach_vm_region_recurse(mach_task_self(), &at, &size, &depth, (vm_region_recurse_info_t)&info, &count) || at >= end) return n;
        n += info.user_tag != VM_MEMORY_APPLICATION_SPECIFIC_1 && info.max_protection;
        at += size;
    }
}

static int usable(uint64_t at) {
    if (!plat_mem_commit(at, 16384)) return 0;
    *(volatile uint64_t *)at = at;
    return *(volatile uint64_t *)at == at;
}

int main(void) {
    mem_init();
    const RtGuestLayout *g = mem_layout();
    const uint64_t heap_end = g->heap.base + g->heap.size;
    const uint64_t ends[] = {rt_layout[0].base, g->stack.base, g->heap.base, heap_end - 16384, g->alias.base, g->alias.base + g->alias.size - 16384,
                             g->kernel.base + g->kernel.size - 16384, g->hostfn.base};
    int ok = 1;
    for (unsigned i = 0; i < sizeof ends / sizeof *ends; i++) ok &= usable(ends[i]);
    void *volatile large = malloc(8 * GIB), *volatile small = malloc(100);   // what the host takes later stays out as well
    int others = strangers(9 * GIB, 62 * GIB) + strangers(448 * GIB, 512 * GIB);
    ok &= large && small && !others;
    // What a plugin's start takes later (plugin_env.c)
    uint64_t pool = (heap_end + 4 * GIB - 1) & -(4 * GIB);
    while (pool < 46 * GIB && !(mem_unclaim(pool, 16 * GIB) && plat_mem_reserve(pool, 16 * GIB, 0))) pool += 4 * GIB;
    ok &= pool < 46 * GIB && !mem_unclaim(pool, 16 * GIB) && usable(pool);
    printf("low %#llx alias %#llx+%llu GiB, %d strangers: %s\n", (unsigned long long)g->aslr.base, (unsigned long long)g->alias.base,
           (unsigned long long)(g->alias.size / GIB), others, ok ? "whole" : "WRONG");
    return !ok;
}
