// Exercise the real reserve policy with deterministic host capacity, without allocating GiBs.
// tests/memory_check.py links the other memory services from the page-model fixture.
#define plat_mem_room simulated_room
#define rt_config simulated_config
#define cfg_get simulated_setting
#include "memory.c"
#include <assert.h>

static uint64_t commit_room, ram_room;
static RtConfig config;
static const char *setting;
void simulated_room(uint64_t *commit, uint64_t *ram) { *commit = commit_room; *ram = ram_room; }
const RtConfig *simulated_config(void) { return &config; }
const char *simulated_setting(const char *name) {
    return !strcmp(name, "TOTK_PHYS_RESERVE_MIB") ? setting : NULL;
}

int main(void) {
    assert(phys_reserve_setting(0) == 2048 * MIB && phys_reserve_setting(1) == 0);
    const char *bad[] = {"-1", "2049", "2GiB", "18446744073709551616", "0"};
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) {
        setting = bad[i];
        assert(!phys_reserve_setting(0));
    }
    setting = "1200";
    phys_reserve_limit = phys_reserve_setting(1);
    layout.pool = 4 * GIB;
    coop_pool_extra = GIB;
    assert(phys_reserve_limit == 1200 * MIB && startup_pool() == 3 * GIB);
    const uint64_t base = layout.pool, heap = 2 * GIB, room = PHYS_RESERVE_KEEP + 512 * MIB;
    commit_room = ram_room = room;
    assert(phys_reserve_fit(base - 4096, 4096, heap) && !phys_reserve_granted);
    assert(!phys_reserve_fit(base, 4096, 0));
    config.plugin_init = "record";
    assert(!phys_reserve_fit(base, 4096, heap));
    config.plugin_init = NULL;
    ram_room--;
    assert(!phys_reserve_fit(base, 4096, heap));
    ram_room = room;
    commit_room--;
    assert(!phys_reserve_fit(base, 4096, heap) && !phys_reserve_granted);
    commit_room = room;
    assert(phys_reserve_fit(base, 4096, heap) && phys_reserve_granted == 512 * MIB);
    assert(reported_pool(base + 4096, heap) == base + 512 * MIB);
    ram_room = PHYS_RESERVE_KEEP;
    assert(phys_reserve_fit(base + 4096, 0, heap));
    assert(!phys_reserve_fit(base + 4096, 4096, heap));
    ram_room = room;
    assert(phys_reserve_fit(base + 512 * MIB, 4096, heap) && phys_reserve_granted == GIB);
    assert(phys_reserve_fit(base + GIB, 176 * MIB, heap) && phys_reserve_granted == 1200 * MIB);
    assert(!phys_reserve_fit(base + 1200 * MIB, 4096, heap));
    assert(!phys_reserve_fit(UINT64_MAX - 1, 4096, heap));
    assert(layout.pool == base && startup_pool() == 3 * GIB);
    puts("physical reserve: passed");
    return 0;
}
