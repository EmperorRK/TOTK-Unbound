// The guest's address space and the SVCs that change it (memory.h): the heap, the memory the game maps for its own heaps, moved
// thread stacks, permissions of module data, and what QueryMemory and GetInfo say about them.
//
// The list of blocks (mem_map.h) is the truth about the guest's side. mem_pages.c makes the host's pages follow it.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "host.h"
#include "layout.h"
#include "mem_map.h"
#include "mem_pages.h"
#include "platform/platform.h"
#ifdef __APPLE__
#include <mach-o/getsect.h>
#include <mach-o/ldsyms.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <mach/vm_statistics.h>
#endif

// What the kernel calls these in QueryMemory, SetMemoryPermission and SetMemoryAttribute
enum { FREE = 0, CODE = 3, CODE_DATA = 4, NORMAL = 5, STACK = 0xb, THREAD_LOCAL = 0xc, INACCESSIBLE = 0x10 };
enum { NO_ACCESS = 0, READ = 1, READ_WRITE = 3, READ_EXECUTE = 5 };
enum { MOVED = 4, PERMISSION_LOCKED = 0x10 };   // attributes: a stack's memory is elsewhere now; its permission is final
// And its results
enum { DONE = 0, NOT_ALIGNED = 0xcc01, WRONG_SIZE = 0xca01, WRONG_STATE = 0xd401, WRONG_PERMISSION = 0xd801, WRONG_REGION = 0xdc01,
       LIMIT_REACHED = 0x10801 };

#define MIB (1ull << 20)
#define GIB (1ull << 30)

static RtGuestLayout layout;
static MemMap map;
static PlatMutex map_lock = PLAT_MUTEX_INIT;   // map and the counts below; shared for reading
static uint64_t mapped_bytes;                  // of the alias region
// Runtime physical mappings may need extra backing for content mods. Keep this separate from
// layout.pool, which controls the game's own heap sizing and GetInfo totals (as with co-op room).
static uint64_t phys_reserve_limit, phys_reserve_granted;
static int phys_reserve_denied, coop_pool_visible;
static uint64_t coop_pool_extra;
static int modules_added;

#define PHYS_RESERVE_STEP_MIB 512u
#define PHYS_RESERVE_DEFAULT_MIB 2048u
#define PHYS_RESERVE_MAX_MIB 2048u
#define PHYS_RESERVE_KEEP (1536ull * MIB)

static uint64_t phys_reserve_setting(int explicit_pool) {
    const char *text = cfg_get("TOTK_PHYS_RESERVE_MIB");
    if (!text || !*text) return explicit_pool ? 0 : PHYS_RESERVE_DEFAULT_MIB * MIB;
    char *end;
    unsigned long long mib = strtoull(text, &end, 10);
    if (end == text || *end || mib > PHYS_RESERVE_MAX_MIB || *text == '-') {
        rt_log("memory: phys_reserve_mib must be 0..%u; reserve disabled", PHYS_RESERVE_MAX_MIB);
        return 0;
    }
    return mib * MIB;
}

// Called only for an allocation that needs the reserve, never for frames or ordinary mappings.
static int phys_reserve_host_room(uint64_t bytes) {
    uint64_t commit, phys;
    plat_mem_room(&commit, &phys);
    if (phys == UINT64_MAX || phys < PHYS_RESERVE_KEEP || bytes > phys - PHYS_RESERVE_KEEP) return 0;
#ifdef _WIN32
    if (commit == UINT64_MAX) return 0;
#endif
    return commit == UINT64_MAX || (commit >= PHYS_RESERVE_KEEP && bytes <= commit - PHYS_RESERVE_KEEP);
}

static uint64_t pool_remaining(uint64_t limit, uint64_t used) {
    return used < limit ? limit - used : 0;
}

// The co-op allowance is additive; hide it only while the game sizes its initial heap so it does not over-grow it.
static uint64_t startup_pool(void) {
    return coop_pool_extra < layout.pool ? layout.pool - coop_pool_extra : layout.pool;
}

static uint64_t physical_pool(void) {
    return layout.pool + phys_reserve_granted;
}

static uint64_t reported_pool(uint64_t used, uint64_t heap) {
    uint64_t initial = startup_pool();
    uint64_t total = (phys_reserve_granted || coop_pool_visible ||
                      (coop_pool_extra && heap && !rt_config()->plugin_init && used >= initial))
                         ? physical_pool()
                         : initial;
    return total < used ? used : total;
}

// Under the exclusive map lock. Never re-hide room already made visible during gameplay.
static void expose_coop_if_needed(uint64_t used, uint64_t heap) {
    if (!coop_pool_visible && coop_pool_extra && startup_pool() < layout.pool &&
        heap && !rt_config()->plugin_init && used >= startup_pool()) {
        coop_pool_visible = 1;
        rt_log("memory: co-op physical allowance now visible: %llu MiB; initial heap budget unchanged",
               (unsigned long long)(coop_pool_extra / MIB));
    }
}

// Under map_lock. Reserve growth is demand-driven and bounded, and never happens
// in plugin pre-init or before the game's heap exists. A grant is a ceiling, not
// an allocation. Keep host RAM and Windows commit headroom on every grant.
static int phys_reserve_fit(uint64_t used, uint64_t missing, uint64_t heap) {
    if (used <= layout.pool && missing <= layout.pool - used) return 1;
    if (!phys_reserve_limit || !heap || rt_config()->plugin_init) return 0;
    uint64_t limit = layout.pool + phys_reserve_limit;
    if (limit < layout.pool || used > limit || missing > limit - used) return 0;
    uint64_t needed = used + missing - layout.pool;
    uint64_t grant = phys_reserve_granted;
    if (needed > grant) {
        const uint64_t step = PHYS_RESERVE_STEP_MIB * MIB;
        grant = ((needed + step - 1) / step) * step;
        if (grant > phys_reserve_limit) grant = phys_reserve_limit;
        if (grant < needed) return 0;
    }
    if (!missing && grant == phys_reserve_granted) return 1;
    // On expansion, ensure the host can cover the requested pages and any
    // additional headroom just granted. Otherwise check only the actual new pages.
    uint64_t room = grant > phys_reserve_granted ? layout.pool + grant - used : missing;
    if (!phys_reserve_host_room(room)) {
        if (!phys_reserve_denied)
            rt_log("memory: physical reserve refused by host RAM/commit guard (needs %llu MiB plus 1536 MiB headroom)",
                   (unsigned long long)((room + MIB - 1) / MIB));
        phys_reserve_denied = 1;
        return 0;
    }
    phys_reserve_denied = 0;
    if (grant > phys_reserve_granted) {
        rt_log("memory: physical reserve %s: %llu -> %llu MiB extra mapping allowance (max %llu MiB); initial heap budget unchanged",
               phys_reserve_granted ? "grew" : "opened",
               (unsigned long long)(phys_reserve_granted / MIB), (unsigned long long)(grant / MIB),
               (unsigned long long)(phys_reserve_limit / MIB));
        phys_reserve_granted = grant;
    }
    return 1;
}

// Owners in the map: blocks of the same kind that belong to different things stay apart. A moved stack has the address it came
// from for an owner.
enum { OF_HOST, BELOW_HEAP, OF_MAIN_THREAD, OF_HEAP, OF_ALIAS, OF_KERNEL, OF_HOST_FUNCTIONS, OF_MODULE /* and its number */ };

static int inside(uint64_t a, uint64_t n, RtRange r) { return a >= r.base && n <= r.size && a - r.base <= r.size - n; }

static void put(uint64_t at, uint64_t end, MemKind kind) {
    if (at < end && !map_set(&map, at, end, kind)) rt_fatal("memory: out of memory for the list of blocks");
}
static void put_range(RtRange r, MemKind kind) { put(r.base, r.base + r.size, kind); }

// ---------------------------------------------------------------- the layout

// The stack and heap regions share a range of 6 GiB, plus what the settings add to the heap:
//   +0 free, +256 MiB the stack region, +512 MiB free, +768 MiB the heap region
#define STACK_AT (256 * MIB)
#define HEAP_AT (768 * MIB)
#define LOW_SIZE (6 * GIB)
#define HEAP_SIZE (4 * GIB)
// The alias region has 64 GiB on a Switch and lies below the modules here. macOS keeps everything from 64 GiB up to the modules
// for itself, so there the region lies above them, as large as the rest of the address space allows, and the stack and heap
// regions begin inside what the program claims (below).
#ifdef __APPLE__
#define LOW_FROM (9 * GIB)
#define ALIAS_SIZE (56 * GIB)
#define ALIAS_FROM(low_end) (RT_ADDRESS_LIMIT - 60 * GIB)
#define ALIAS_END (RT_ADDRESS_LIMIT - 4 * GIB)
#else
#define LOW_FROM (4 * GIB)
#define ALIAS_SIZE (64 * GIB)
#define ALIAS_FROM(low_end) (low_end)
#define ALIAS_END MOD_MAIN_BASE
#endif
#define POOL_SIZE (3285 * MIB)   // what an application gets on a Switch
static uint64_t low_size;

#ifdef __APPLE__
// Before the first line of ours runs, a closed reservation of 24 GiB with malloc's first chunks in it lies at a random place
// between 448 and 512 GiB, and the system's libraries fill 6 to 63 GiB. The kernel maps the segments of a program before both, and when they span the libraries' place
// it puts those at 2 TiB. So two empty segments without access lie over the guest's memory; tools/build_kit.py GUEST_SEGMENTS
// has their addresses. All segments move up together by a random amount (0 to 79 MiB in 50 starts), which leaves a gap below
// the upper one. Each range is given back right before it is reserved, and the rest stays closed to everybody.
#ifdef RT_GUEST_SEGMENTS
__asm__(".zerofill __GUEST_LOW,__guest,_rt_guest_low,0xd80000000,14\n"      // 54 GiB from 8 GiB on
        ".no_dead_strip _rt_guest_low\n"
        ".zerofill __GUEST_HIGH,__guest,_rt_guest_high,0x1000000000,14\n"   // 64 GiB from 448 GiB on
        ".no_dead_strip _rt_guest_high\n");
#endif

typedef struct { mach_vm_address_t at; mach_vm_size_t size; vm_region_submap_info_data_64_t info; } Mapping;

// The first mapping that ends after m->at. 0: there is none
static int next_mapping(Mapping *m) {
    natural_t depth = 0;
    mach_msg_type_number_t n = VM_REGION_SUBMAP_INFO_COUNT_64;
    return mach_vm_region_recurse(mach_task_self(), &m->at, &m->size, &depth, (vm_region_recurse_info_t)&m->info, &n) == KERN_SUCCESS;
}

// Whether it is a part of our segments that was not given back. What is reserved there instead can be opened.
static int is_claim(const Mapping *m) {
    static const char *const names[] = {"__GUEST_LOW", "__GUEST_HIGH"};
    for (int i = 0; i < 2 && m->info.max_protection == VM_PROT_NONE; i++) {
        unsigned long size = 0;
        uint64_t base = (uintptr_t)getsegmentdata(&_mh_execute_header, names[i], &size);
        if (base && m->at >= base && m->at + m->size <= base + size) return 1;
    }
    return 0;
}

// Gives back our claim to a range, unless something else lies there, too. 1 if there was one
int mem_unclaim(uint64_t base, uint64_t size) {
    const uint64_t from = base & ~(uint64_t)(vm_page_size - 1), end = align_up(base + size, vm_page_size);
    int ours = 0;
    for (Mapping m = {.at = from}; next_mapping(&m) && m.at < end; m.at += m.size, ours = 1)
        if (!is_claim(&m)) return 0;
    return ours && mach_vm_deallocate(mach_task_self(), from, end - from) == KERN_SUCCESS;
}

// Who is in the way, in the log and for the next start, whose log file begins anew
static void log_holders(uint64_t from, uint64_t end, const char *what) {
    enum { MOST = 4 };
    char text[640];
    int n = snprintf(text, sizeof text, "%s, %#llx to %#llx:", what, (unsigned long long)from, (unsigned long long)end), seen = 0;
    for (Mapping m = {.at = from}; seen < MOST && next_mapping(&m) && m.at < end; m.at += m.size) {
        if (is_claim(&m)) continue;
        for (Mapping next = {.at = m.at + m.size}; next_mapping(&next) && next.at == m.at + m.size && next.at < end &&
             next.info.user_tag == m.info.user_tag && !is_claim(&next); next.at += next.size) m.size += next.size;   // large ones come in pieces
        const unsigned tag = m.info.user_tag;
        const char *who = m.info.is_submap ? "the system's libraries" : tag == VM_MEMORY_STACK ? "a stack" :
                          tag && tag <= VM_MEMORY_MALLOC_NANO ? "malloc" : tag == VM_MEMORY_APPLICATION_SPECIFIC_1 ? "the guest's memory" :
                          m.info.max_protection == VM_PROT_NONE ? "a closed reservation, as around malloc's first chunks" : "something else";
        n += snprintf(text + n, sizeof text - (size_t)n, "%s %#llx to %#llx is %s (tag %u)", seen++ ? "," : "", (unsigned long long)m.at,
                      (unsigned long long)(m.at + m.size), who, tag);
    }
    rt_log("memory: no room for %s%s", text, seen ? "" : " nothing is there now");
    plat_setenv("TOTK_REEXEC_WHY", text);
}

static void log_starts(void) {
    const char *starts = getenv("TOTK_REEXEC"), *why = getenv("TOTK_REEXEC_WHY");
    if (!starts || !why) return;
    rt_log("memory: started again %s times, last for want of room for %s", starts, why);
    plat_setenv("TOTK_REEXEC_WHY", NULL);
}
#else
static int mem_unclaim(uint64_t base, uint64_t size) { return (void)base, (void)size, 0; }
static void log_holders(uint64_t from, uint64_t end, const char *what) { (void)from, (void)end, (void)what; }
static void log_starts(void) {}
#endif

static int take(uint64_t base, uint64_t size, int watch) {
    return plat_mem_reserve(base, size, watch) || (mem_unclaim(base, size) && plat_mem_reserve(base, size, watch));
}

// Windows puts libraries, heaps and stacks at random places, new ones at every start
static void start_again(const char *what) {
    enum { MOST_STARTS = 20 };
    const char *setting = cfg_get("TOTK_REEXEC");
    int starts = setting ? atoi(setting) : 0;
    if (starts >= MOST_STARTS) rt_fatal("memory: no room for %s, also after %d new starts", what, starts);
    char text[16];
    snprintf(text, sizeof text, "%d", starts + 1);
    plat_setenv("TOTK_REEXEC", text);
    plat_reexec();
}

void mem_reserve_fixed(uint64_t base, uint64_t size, const char *what) {
    if (take(base, size, 0)) return;
    log_holders(base, base + size, what);
    start_again(what);
}

// The first free range of the size between from and end, at a multiple of step
static uint64_t reserve_between(uint64_t from, uint64_t end, uint64_t size, uint64_t step, const char *what) {
    for (uint64_t at = align_up(from, step); at + size <= end; at += step)
        if (take(at, size, 1)) return at;
    log_holders(from, end, what);
    start_again(what);
    return 0;
}

void mem_init(void) {
    if (layout.pool) return;
    const RtLayoutEntry *last = &rt_layout[rt_layout_count - 1];
    uint64_t modules_end = align_up(last->base + last->size, 0x10000);
    if (modules_end > RT_KERNEL_BASE) rt_fatal("memory: the modules reach into the kernel region, to %#llx", (unsigned long long)modules_end);
    mem_reserve_fixed(MOD_MAIN_BASE, modules_end - MOD_MAIN_BASE, "the modules");
    mem_reserve_fixed(RT_KERNEL_BASE, RT_KERNEL_SIZE, "the kernel region");
    mem_reserve_fixed(RT_HOSTFN_BASE, RT_HOSTFN_SIZE, "the host functions");

    // The settings are read here: after the fixed places are taken, and before the first of these functions asks for one.
    // They have an order: res_heap_extra_bytes decides on the resolution, which the size of the texture heap depends on.
    cfg_init();
    const char *pool = cfg_get("TOTK_APP_POOL");
    phys_reserve_limit = phys_reserve_setting(pool != NULL);
    coop_pool_extra = res_coop_pool_extra_bytes();
    uint64_t resolution = res_heap_extra_bytes(), grass = res_grass_heap_extra_bytes(), textures = res_tex_heap_pool_bytes();
    uint64_t actors = res_actor_heap_extra_bytes(), mods = mod_heaps_extra_bytes();
    uint64_t more_heap = textures + grass + actors + mods;
    low_size = LOW_SIZE + align_up(textures + actors, GIB);   // the rest fits into the 6 GiB

    uint64_t low = reserve_between(LOW_FROM, MOD_MAIN_BASE, low_size, GIB, "the stack and heap regions");
    uint64_t alias = reserve_between(ALIAS_FROM(low + low_size), ALIAS_END, ALIAS_SIZE, 4 * GIB, "the alias region");
    log_starts();
    layout = (RtGuestLayout){
        .aslr = {low, RT_ADDRESS_LIMIT - low},
        .stack = {low + STACK_AT, 256 * MIB},
        .heap = {low + HEAP_AT, HEAP_SIZE + more_heap},
        .alias = {alias, ALIAS_SIZE},
        .kernel = {RT_KERNEL_BASE, RT_KERNEL_SIZE},
        .hostfn = {RT_HOSTFN_BASE, RT_HOSTFN_SIZE},
        .pool = pool ? strtoull(pool, NULL, 0) : POOL_SIZE + resolution + more_heap + coop_pool_extra,
    };
    if (!layout.pool) rt_fatal("memory: TOTK_APP_POOL is 0");
    if (coop_pool_extra >= layout.pool) {
        rt_log("memory: explicit pool cannot contain co-op allowance; treating override as total budget");
        coop_pool_extra = 0;
    }
    pages_init((RtRange){low, low_size}, layout.alias, layout.heap);

    // What is the host's looks like code to the guest, so that it does not try to put anything there
    if (!map_init(&map, RT_ADDRESS_LIMIT, (MemKind){CODE, READ_EXECUTE, 0, OF_HOST})) rt_fatal("memory: out of memory at the start");
    put(0, low, (MemKind){FREE, NO_ACCESS, 0, OF_HOST});
    put(low, layout.heap.base, (MemKind){FREE, NO_ACCESS, 0, BELOW_HEAP});
    put(layout.heap.base, low + low_size, (MemKind){FREE, NO_ACCESS, 0, OF_HEAP});
    put_range(layout.alias, (MemKind){FREE, NO_ACCESS, 0, OF_ALIAS});
    put_range(layout.kernel, (MemKind){THREAD_LOCAL, READ_WRITE, 0, OF_KERNEL});
    put_range(layout.hostfn, (MemKind){INACCESSIBLE, NO_ACCESS, 0, OF_HOST_FUNCTIONS});
}

const RtGuestLayout *mem_layout(void) { return &layout; }

// The modules come after mem_init, all at once. Every SVC has them entered first. With the lock.
static void add_modules(void) {
    if (modules_added || !ldr_count()) return;
    for (int i = 0; i < ldr_count(); i++) {
        const RtLoaded *m = ldr_module(i);
        uint64_t constants = m->base + align_up(m->text_end, PAGE), data = m->base + m->data_off, owner = OF_MODULE + (uint64_t)i;
        put(m->base, constants, (MemKind){CODE, READ_EXECUTE, 0, owner});
        put(constants, data, (MemKind){CODE, READ, 0, owner});
        put(data, m->base + m->size, (MemKind){CODE_DATA, READ_WRITE, 0, owner});
    }
    __atomic_store_n(&modules_added, 1, __ATOMIC_RELEASE);
}

static void lock_map(void) {
    plat_mutex_lock(&map_lock);
    add_modules();
}

static uint64_t image_bytes(void) {
    uint64_t sum = 0;
    for (int i = 0; i < ldr_count(); i++) sum += ldr_module(i)->size;
    return align_up(sum, PAGE);
}

// ---------------------------------------------------------------- the pool

// The game makes its heap as large as the pool allows: all of it but its own image and 1 GiB and a bit. With ZGW on 1.2.1 at
// 3840x2160 it starts with a heap of 3008 MiB. From 3016 MiB on it dies while it loads the material shaders, since ZGW then
// picks a layout with larger heaps (mode 1), on top of ours. In mode 0, and without ZGW, heaps up to 5236 MiB were fine. So
// the pool is held down on 1.2.1, unless the port knows how to keep every plugin of the build in mode 0. What the larger heaps
// need then comes out of the part of the heap that nothing has a name for.
#define LARGEST_HEAP (3008 * MIB)
#define NOT_IN_HEAP 0x4355c000ull   // pool - image - heap, the same at two pool sizes

// Once, when the game first asks for the pool or a heap. With the lock.
static void hold_pool_down(void) {
    static int decided;
    if (decided || !ldr_count()) return;
    decided = 1;
    if (rt_game_version != 121 || cfg_get("TOTK_APP_POOL")) return;
    // Keep the 1.2.1 heap cap on the local heap budget, not co-op's separate mapping allowance.
    uint64_t most = image_bytes() + LARGEST_HEAP + NOT_IN_HEAP + coop_pool_extra;
    if (plugins_heap_known()) {
        rt_log("memory: the pool stays at %#llx, as no plugin of this build can change the layout of the game's heap",
               (unsigned long long)layout.pool);
    } else if (layout.pool > most) {
        rt_log("memory: the pool is %#llx instead of %#llx, for a heap of %llu MiB, the largest one the game starts with",
               (unsigned long long)most, (unsigned long long)layout.pool, LARGEST_HEAP / MIB);
        layout.pool = most;
    }
}

int mem_info(uint32_t id, uint64_t *out) {
    switch (id) {
    case 2: *out = layout.alias.base; return 1;
    case 3: *out = layout.alias.size; return 1;
    case 4: *out = layout.heap.base; return 1;
    case 5: *out = layout.heap.size; return 1;
    case 12: *out = layout.aslr.base; return 1;
    case 13: *out = layout.aslr.size; return 1;
    case 14: *out = layout.stack.base; return 1;
    case 15: *out = layout.stack.size; return 1;
    case 6: case 21:   // memory in all, and without what the kernel uses for it
        lock_map();
        hold_pool_down();
        uint64_t heap = pages_heap_size(), used = image_bytes() + heap + mapped_bytes;
        expose_coop_if_needed(used, heap);
        // Hide co-op room while sizing the initial heap, then expose it before unsigned total - used can wrap.
        *out = reported_pool(used, heap);
        plat_mutex_unlock(&map_lock);
        return 1;
    case 7: case 22:   // of that in use
        plat_mutex_lock_shared(&map_lock);
        *out = image_bytes() + pages_heap_size() + mapped_bytes;
        plat_mutex_unlock_shared(&map_lock);
        return 1;
    case 16: *out = 32 * MIB; return 1;                // for the kernel's own lists about this memory
    case 17: *out = 16 * MIB + 96 * 1024; return 1;    // used of those
    case 28: *out = 0; return 1;                       // what the alias region has beyond its size
    default: return 0;
    }
}

// Read-only diagnostic snapshot, called at low frequency from the render thread. All counts
// are captured under the same lock (not separate GetInfo calls). No guest memory is changed.
int mem_reserve_snapshot(uint64_t v[5]) {
    plat_mutex_lock_shared(&map_lock);
    uint64_t granted = phys_reserve_granted;
    uint64_t heap = pages_heap_size();
    v[1] = image_bytes() + heap + mapped_bytes;
    v[0] = reported_pool(v[1], heap);
    v[2] = mapped_bytes;
    v[3] = granted;
    v[4] = heap;
    plat_mutex_unlock_shared(&map_lock);
    return granted != 0;
}

// ---------------------------------------------------------------- SetHeapSize

uint32_t mem_set_heap_size(uint64_t size, uint64_t *addr) {
    lock_map();
    hold_pool_down();
    uint64_t base = layout.heap.base, before = pages_heap_size(), image = image_bytes();
    const char *refused = size > layout.heap.size ? "more than the heap region" : size % (2 * MIB) ? "no multiple of 2 MiB" :
                          size > pool_remaining(layout.pool, image + mapped_bytes) ? "more than the pool has left" : NULL;
    if (size < before)   // memory that a stack was moved away from has to stay
        MEM_BLOCKS(&map, b, base + size, base + before) if (b.kind.attr == MOVED) refused = "a stack is in the way";
    // In the log each time: a refusal ends the game's start, and this shows how large its heap is
    rt_log("memory: SetHeapSize %#llx (%llu MiB): heap region %#llx, pool %#llx, image %#llx, alias in use %#llx%s%s",
           (unsigned long long)size, (unsigned long long)(size / MIB), (unsigned long long)layout.heap.size, (unsigned long long)layout.pool,
           (unsigned long long)image, (unsigned long long)mapped_bytes, refused ? " - refused, " : "", refused ? refused : "");
    if (!refused) {
        pages_resize_heap(size);
        put(base + before, base + size, (MemKind){NORMAL, READ_WRITE, 0, OF_HEAP});
        put(base + size, base + before, (MemKind){FREE, NO_ACCESS, 0, OF_HEAP});
    }
    plat_mutex_unlock(&map_lock);
    if (refused) return WRONG_STATE;
    if (addr) *addr = base;
    return DONE;
}

// ---------------------------------------------------------------- MapPhysicalMemory, UnmapPhysicalMemory

#ifdef __APPLE__
// How far apart the addresses lie that the game uses in the alias region: it decides how small the region could be. Logged
// when an end moves by 64 MiB or more, and exactly at the end.
static uint64_t alias_low = UINT64_MAX, alias_high, said_low = UINT64_MAX, said_high;
static void say_alias_use(void) {
    if (alias_high)
        rt_log("memory: alias region used from +%#llx to +%#llx of it (%llu MiB apart)", (unsigned long long)(alias_low - layout.alias.base),
               (unsigned long long)(alias_high - layout.alias.base), (unsigned long long)((alias_high - alias_low) / MIB));
}
static void note_alias_use(uint64_t a, uint64_t n) {   // with map_lock
    if (!alias_high) atexit(say_alias_use);
    if (a < alias_low) alias_low = a;
    if (a + n > alias_high) alias_high = a + n;
    if (said_low - alias_low < 64 * MIB && alias_high - said_high < 64 * MIB && said_high) return;
    said_low = alias_low, said_high = alias_high;
    say_alias_use();
}
#endif

// The game's heaps grow by mapping ranges again of which they have a part already. The kernel then maps what is missing and
// does not touch the rest.
uint32_t mem_map_physical(uint64_t a, uint64_t n) {
    if (!n || (a | n) % PAGE) return NOT_ALIGNED;
    if (!inside(a, n, layout.alias)) return WRONG_REGION;
    lock_map();
    uint64_t missing = 0;
    MEM_BLOCKS(&map, b, a, a + n) if (b.kind.state == FREE) missing += b.end - b.at;
    uint64_t heap = pages_heap_size(), used = mapped_bytes + heap + image_bytes();
    int fits = phys_reserve_fit(used, missing, heap);
    if (fits) {
        MEM_BLOCKS(&map, b, a, a + n) {
            if (b.kind.state != FREE) continue;
            pages_commit(b.at, b.end - b.at, "memory the game maps");
            put(b.at, b.end, (MemKind){NORMAL, READ_WRITE, 0, OF_ALIAS});
        }
        mapped_bytes += missing;
#ifdef __APPLE__
        note_alias_use(a, n);
#endif
        expose_coop_if_needed(used + missing, heap);
    } else {   // the game can deal with it, but it should not happen
        rt_log("memory: MapPhysicalMemory %#llx+%#llx: only %#llx of the pool left", (unsigned long long)a, (unsigned long long)n,
               (unsigned long long)pool_remaining(physical_pool(), used));
    }
    plat_mutex_unlock(&map_lock);
    return fits ? DONE : LIMIT_REACHED;
}

uint32_t mem_unmap_physical(uint64_t a, uint64_t n) {
    if (!n || (a | n) % PAGE) return NOT_ALIGNED;
    if (!inside(a, n, layout.alias)) return WRONG_REGION;
    lock_map();
    int moved = 0;
    MEM_BLOCKS(&map, b, a, a + n) moved |= b.kind.attr == MOVED;
    if (!moved)
        MEM_BLOCKS(&map, b, a, a + n) {
            if (b.kind.state != NORMAL) continue;
            pages_decommit(b.at, b.end - b.at, "memory the game maps");
            put(b.at, b.end, (MemKind){FREE, NO_ACCESS, 0, OF_ALIAS});
            mapped_bytes -= b.end - b.at;
        }
    plat_mutex_unlock(&map_lock);
    if (moved) rt_log("memory: UnmapPhysicalMemory %#llx+%#llx: a stack is in the way", (unsigned long long)a, (unsigned long long)n);
    return moved ? WRONG_REGION : DONE;
}

// ---------------------------------------------------------------- MapMemory, UnmapMemory

// The SDK moves the memory of a thread's stack into the stack region, and back when the thread is gone. The kernel maps the
// same memory at another address. Here the contents are copied, which nobody can tell, since the old place has no access.
static int is_all(uint64_t a, uint64_t n, uint8_t state) {
    int all = 1;
    MEM_BLOCKS(&map, b, a, a + n) all &= b.kind.state == state && !b.kind.attr;
    return all;
}

static uint32_t check_move(uint64_t to, uint64_t from, uint64_t n) {
    if (!n || (to | from | n) % PAGE) return NOT_ALIGNED;
    if (!inside(to, n, layout.stack)) return WRONG_REGION;
    if (!inside(from, n, layout.alias) && !inside(from, n, (RtRange){layout.heap.base, pages_heap_size()})) return WRONG_REGION;
    return DONE;
}

static void *host(uint64_t a) { return (void *)(uintptr_t)a; }

// The kernel makes the main thread's stack itself, at a place the SDK then avoids
void mem_main_stack(uint64_t at, uint64_t n) {
    lock_map();
    pages_commit(at, n, "the main thread's stack");
    put(at, at + n, (MemKind){STACK, READ_WRITE, 0, OF_MAIN_THREAD});
    plat_mutex_unlock(&map_lock);
}

static int main_stack_in(uint64_t a, uint64_t n) {
    if (!n || a + n < a || a + n > RT_ADDRESS_LIMIT) return 0;
    MEM_BLOCKS(&map, b, a, a + n) if (b.kind.state == STACK && b.kind.owner == OF_MAIN_THREAD) return 1;
    return 0;
}

uint32_t mem_map(uint64_t to, uint64_t from, uint64_t n) {
    lock_map();
    uint32_t result = main_stack_in(to, n) ? WRONG_STATE : check_move(to, from, n);
    if (!result && (!is_all(to, n, FREE) || !is_all(from, n, NORMAL))) result = WRONG_REGION;
    if (!result) {
        pages_commit(to, n, "a stack");
        memcpy(host(to), host(from), n);
        pages_protect(from, n, PLAT_PROT_NONE, "the memory of a stack");
        uint64_t owner = map_find(&map, from).kind.owner;
        put(to, to + n, (MemKind){STACK, READ_WRITE, 0, from});
        put(from, from + n, (MemKind){NORMAL, NO_ACCESS, MOVED, owner << 40 | to});   // both ways to find the other
    }
    plat_mutex_unlock(&map_lock);
    return result;
}

uint32_t mem_unmap(uint64_t to, uint64_t from, uint64_t n) {
    lock_map();
    uint32_t result = check_move(to, from, n);
    if (!result) {
        MemBlock stack = map_find(&map, to);
        if (stack.at != to || stack.end != to + n || stack.kind.state != STACK || stack.kind.owner != from) result = WRONG_STATE;
    }
    if (!result) {
        pages_protect(from, n, PLAT_PROT_RW, "the memory of a stack");
        memcpy(host(from), host(to), n);
        pages_decommit(to, n, "a stack");
        put(to, to + n, (MemKind){FREE, NO_ACCESS, 0, BELOW_HEAP});
        put(from, from + n, (MemKind){NORMAL, READ_WRITE, 0, map_find(&map, from).kind.owner >> 40});
    }
    plat_mutex_unlock(&map_lock);
    return result;
}

// ---------------------------------------------------------------- SetMemoryPermission, SetMemoryAttribute

int mem_plugin_writes;

static int is_module_data(uint64_t a, uint64_t n) {
    for (int i = 0; i < ldr_count(); i++) {
        const RtLoaded *m = ldr_module(i);
        if (inside(a, n, (RtRange){m->base + m->data_off, m->size - m->data_off})) return 1;
    }
    return 0;
}

uint32_t mem_set_permission(uint64_t a, uint64_t n, uint32_t perm) {
    if (a % PAGE) return NOT_ALIGNED;
    if (!n || n % PAGE) return WRONG_SIZE;
    if (perm != NO_ACCESS && perm != READ && perm != READ_WRITE) return WRONG_PERMISSION;
    lock_map();
    int open = is_module_data(a, n);
    if (open) MEM_BLOCKS(&map, b, a, a + n) open &= !(b.kind.attr & PERMISSION_LOCKED);
    // The SDK makes the pointer tables of each module read-only at its start. A mod may write to them later all the same
    // (Zonai Fieldworks does, #1451), and the loaders such mods are made for let it. So with a plugin they stay writable here,
    // and only the guest is told that they are not.
    int stays = perm == READ && mem_plugin_writes;
    if (open) {
        pages_protect(a, n, perm == READ_WRITE || stays ? PLAT_PROT_RW : perm == READ ? PLAT_PROT_READ : PLAT_PROT_NONE, "module data");
        put(a, a + n, (MemKind){CODE_DATA, (uint8_t)perm, 0, map_find(&map, a).kind.owner});
    }
    plat_mutex_unlock(&map_lock);
    if (!open) return WRONG_STATE;
    char where[128];
    rt_log("memory: %s, size %#llx: permission %u%s", ldr_describe(a, where, sizeof where), (unsigned long long)n, perm,
           stays ? ", but still writable for the plugins" : "");
    return DONE;
}

// Only to make a permission final, which is all the SDK does with it
uint32_t mem_set_attribute(uint64_t a, uint64_t n, uint32_t mask, uint32_t value) {
    if (a % PAGE) return NOT_ALIGNED;
    if (!n || n % PAGE) return WRONG_SIZE;
    if (mask != PERMISSION_LOCKED || value != PERMISSION_LOCKED) return WRONG_PERMISSION;
    lock_map();
    int data = is_module_data(a, n);
    if (data)
        MEM_BLOCKS(&map, b, a, a + n) {
            b.kind.attr |= PERMISSION_LOCKED;
            put(b.at, b.end, b.kind);
        }
    plat_mutex_unlock(&map_lock);
    return data ? DONE : WRONG_STATE;
}

// ---------------------------------------------------------------- what is where

void (*mem_query_hook)(uint64_t a, RtMemoryInfo *r);

uint32_t mem_query(uint64_t a, RtMemoryInfo *out) {
    RtMemoryInfo r = {.base = RT_ADDRESS_LIMIT, .size = 0 - RT_ADDRESS_LIMIT, .state = INACCESSIBLE};   // beyond all addresses
    if (!__atomic_load_n(&modules_added, __ATOMIC_ACQUIRE)) {
        lock_map();
        plat_mutex_unlock(&map_lock);
    }
    plat_mutex_lock_shared(&map_lock);
    if (a < RT_ADDRESS_LIMIT) {
        MemBlock b = map_find(&map, a);
        r = (RtMemoryInfo){.base = b.at, .size = b.end - b.at, .state = b.kind.state, .attr = b.kind.attr, .perm = b.kind.perm};
    }
    plat_mutex_unlock_shared(&map_lock);
    if (mem_query_hook) mem_query_hook(a, &r);
    if (out) *out = r;
    return DONE;
}

// Those who look into the game's objects check every pointer before they follow it, some dozens at a time. Asking the system
// takes 10 us and more, but objects are in the heap and in modules, and those are always readable. (Not a stack's memory while
// the stack is elsewhere; no object is there.)
int mem_guest_readable(uint64_t a, uint64_t n) {
    if (a + n < a) return 0;
    if (inside(a, n, (RtRange){layout.heap.base, pages_heap_size()})) return 1;
    for (int i = 0; i < ldr_count(); i++)
        if (inside(a, n, (RtRange){ldr_module(i)->base, ldr_module(i)->size})) return 1;
    return plat_mem_readable(a, n);
}
