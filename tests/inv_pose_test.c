// Inventory pose playback (runtime/inv_pose.c) without a game:
// clang -std=gnu11 -Iruntime -Igenerated/v121 tests/inv_pose_test.c -o <out> && <out>
#include "../runtime/inv_pose.c"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

const int rt_game_version = 121;
static uint64_t clock_ns = 1000000000ull;
static uint64_t cur_doll;
static int cur_armor_rows = 1;
static int locked, favorites;
static unsigned version;
void plat_mutex_lock(PlatMutex *m) { (void)m; if (locked++) abort(); }
void plat_mutex_unlock(PlatMutex *m) { (void)m; if (--locked) abort(); }
unsigned cfg_set_version(void) { return version; }
int cfg_bool(const char *key) { (void)key; return favorites; }
const char *cfg_value(const char *key) { (void)key; return favorites ? "001" : ""; }
int zgw_inventory_favorites_active(void) { return favorites; }
int zgw_pose_catalog_count(void) { return 1; }
const char *zgw_pose_catalog_id(int i) { return i == 0 ? "001" : ""; }
int zgw_pose_ordered(int inventory, int favorites_only, uint8_t out[ZGW_POSES_MAX]) {
    (void)inventory;
    (void)favorites_only;
    out[0] = 0;
    return 1;
}

// Fake low address (< 4 GiB) that simulates where host statics (`named`, `names`) sit in a non-PIE Linux build.
enum { LOW_NAMED = 0x401000ull };

// Fake guest objects backing doll -> parts -> as -> holder -> player -> slots/graphs.
static uint8_t actor_buf[0x240];
static uint8_t parts_buf[0x50];
static uint8_t as_buf[0x28];
static uint8_t holder_buf[0x28];
static uint8_t player_buf[0x70];
static uint8_t slots_buf[SLOT_SIZE * 2];
static uint8_t ctrl0_buf[0x20];
static uint8_t ctrl1_buf[0x20];
static uint8_t graphs_buf[0x20];
static uint64_t graph_list[1];
static uint8_t graph0_buf[0x38];
static uint8_t anims_buf[0x20];
static uint64_t anims_vtbl[4];

static const char *const FACE_CMD = "FaceWait";
static const char *const GAME_STANCE = STANCE;
static char last_played[64];
static int play_calls;

enum { FAKE_FIND_FN = 0x7100001000ull };

uint64_t plat_now_ns(void) { return clock_ns; }
void rt_log(const char *f, ...) { (void)f; }
uint64_t inv_doll(void) { return cur_doll; }
int inv_armor_rows(void) { return cur_armor_rows; }

int plat_mem_read(uint64_t addr, void *out, size_t n) {
    if (addr < 0x10000) return 0;
    if (addr >= LOW_NAMED && addr + n <= LOW_NAMED + sizeof named) {
        memcpy(out, named + (addr - LOW_NAMED), n);
        return 1;
    }
    memcpy(out, (const void *)(uintptr_t)addr, n);
    return 1;
}

uint64_t rt_call(Cpu *c, uint64_t fn, int n, ...) {
    (void)c;
    va_list ap;
    va_start(ap, n);
    uint64_t a0 = n > 0 ? va_arg(ap, uint64_t) : 0;
    uint64_t a1 = n > 1 ? va_arg(ap, uint64_t) : 0;
    uint64_t a2 = n > 2 ? va_arg(ap, uint64_t) : 0;
    va_end(ap);

    if (fn == FAKE_FIND_FN) {
        (void)a0;
        (void)a1;
        const char *name = (const char *)(uintptr_t)(*(const uint64_t *)(uintptr_t)a2);
        if (!strcmp(name, "SelfCameraPose_RaiseHandL") || !strcmp(name, "ZGW_Selfie_SP_001")) return 0;
        return 0x8000;
    }
    if (fn == MOD_MAIN_BASE + 0x6b4fd0ull) {
        const PlayRequest *r = (const PlayRequest *)(uintptr_t)a0;
        const char *name = (const char *)(uintptr_t)r->name;
        snprintf(last_played, sizeof last_played, "%s", name);
        play_calls++;
        // The game updates the slot's command pointer to the animation name that started playing.
        *(uint64_t *)(ctrl1_buf + SLOT_COMMAND) = (uint64_t)(uintptr_t)last_played;
        return 1;
    }
    return 0;
}

static void setup_doll(void) {
    memset(actor_buf, 0, sizeof actor_buf);
    memset(parts_buf, 0, sizeof parts_buf);
    memset(as_buf, 0, sizeof as_buf);
    memset(holder_buf, 0, sizeof holder_buf);
    memset(player_buf, 0, sizeof player_buf);
    memset(slots_buf, 0, sizeof slots_buf);
    memset(ctrl0_buf, 0, sizeof ctrl0_buf);
    memset(ctrl1_buf, 0, sizeof ctrl1_buf);
    memset(graphs_buf, 0, sizeof graphs_buf);
    memset(graph0_buf, 0, sizeof graph0_buf);
    memset(anims_buf, 0, sizeof anims_buf);
    memset(anims_vtbl, 0, sizeof anims_vtbl);

    *(uint64_t *)(actor_buf + ACTOR_PARTS) = (uint64_t)(uintptr_t)parts_buf;
    *(uint64_t *)(parts_buf + PART_AS) = (uint64_t)(uintptr_t)as_buf;
    *(uint64_t *)(as_buf + AS_HOLDER) = (uint64_t)(uintptr_t)holder_buf;
    *(uint64_t *)(holder_buf + HOLDER_PLAYER) = (uint64_t)(uintptr_t)player_buf;

    *(int32_t *)(player_buf + PLAYER_SLOTS) = 2;
    *(uint64_t *)(player_buf + PLAYER_SLOT) = (uint64_t)(uintptr_t)slots_buf;
    *(uint64_t *)(slots_buf + SLOT_SIZE * 0) = (uint64_t)(uintptr_t)ctrl0_buf;
    *(uint64_t *)(slots_buf + SLOT_SIZE * 1) = (uint64_t)(uintptr_t)ctrl1_buf;
    *(uint64_t *)(ctrl0_buf + SLOT_COMMAND) = (uint64_t)(uintptr_t)FACE_CMD;
    *(uint64_t *)(ctrl1_buf + SLOT_COMMAND) = (uint64_t)(uintptr_t)GAME_STANCE;

    *(uint64_t *)(player_buf + PLAYER_GRAPHS) = (uint64_t)(uintptr_t)graphs_buf;
    *(int32_t *)(graphs_buf + GRAPHS_N) = 1;
    *(uint64_t *)(graphs_buf + GRAPHS_AT) = (uint64_t)(uintptr_t)graph_list;
    graph_list[0] = (uint64_t)(uintptr_t)graph0_buf;
    *(uint64_t *)(graph0_buf + GRAPH_ANIMS) = (uint64_t)(uintptr_t)anims_buf;
    *(uint64_t *)(anims_buf + 0) = (uint64_t)(uintptr_t)anims_vtbl;
    anims_vtbl[ANIMS_FIND / 8] = FAKE_FIND_FN;

    cur_doll = (uint64_t)(uintptr_t)actor_buf;
    cur_armor_rows = 1;
    play_calls = 0;
    last_played[0] = 0;
}

static int checks, failures;
#define CHECK(c) (checks++, (c) ? 0 : (failures++, printf("line %d: %s\n", __LINE__, #c)))

int main(void) {
    Cpu cpu = {0};
    setup_doll();

    // First frame discovers the body slot (1) and the two poses.
    inv_pose_frame(&cpu);
    CHECK(on.body == 2);
    CHECK(inv_pose_count() == 2);
    CHECK(play_calls == 0);

    // Low address (< 4 GiB) in SLOT_COMMAND must still be readable (non-PIE Linux host statics).
    char runs[64];
    *(uint64_t *)(ctrl1_buf + SLOT_COMMAND) = LOW_NAMED;
    CHECK(playing((uint64_t)(uintptr_t)player_buf, 1, runs) && !strcmp(runs, STANCE));
    // Null / unmapped low addresses (< 0x10000) are still rejected.
    *(uint64_t *)(ctrl1_buf + SLOT_COMMAND) = 0x100;
    CHECK(!playing((uint64_t)(uintptr_t)player_buf, 1, runs));
    *(uint64_t *)(ctrl1_buf + SLOT_COMMAND) = (uint64_t)(uintptr_t)GAME_STANCE;

    // Choosing pose 1 plays it and tags SLOT_COMMAND with `named`.
    inv_pose_choose(1);
    inv_pose_frame(&cpu);
    CHECK(play_calls == 1 && !strcmp(last_played, "SelfCameraPose_RaiseHandL"));
    CHECK(*(uint64_t *)(ctrl1_buf + SLOT_COMMAND) == (uint64_t)(uintptr_t)named);

    // Same pose held on next frame does not replay.
    inv_pose_frame(&cpu);
    CHECK(play_calls == 1);

    // Switching to pose 2 works immediately without reopening the inventory, even when SLOT_COMMAND sits below 4 GiB.
    *(uint64_t *)(ctrl1_buf + SLOT_COMMAND) = LOW_NAMED;
    inv_pose_choose(1);
    inv_pose_frame(&cpu);
    CHECK(play_calls == 2 && !strcmp(last_played, "ZGW_Selfie_SP_001"));
    CHECK(*(uint64_t *)(ctrl1_buf + SLOT_COMMAND) == (uint64_t)(uintptr_t)named);

    // Clearing the pose (ZL+ZR) restores the game's stance.
    inv_pose_choose(0);
    inv_pose_frame(&cpu);
    CHECK(play_calls == 3 && !strcmp(last_played, STANCE));
    CHECK(on.pose == 0);

    // Leaving the armor screen while a pose is active restores the game's stance too.
    inv_pose_choose(1);
    inv_pose_frame(&cpu);
    CHECK(play_calls == 4 && on.pose == 1);
    cur_armor_rows = 0;
    inv_pose_frame(&cpu);
    CHECK(play_calls == 5 && !strcmp(last_played, STANCE) && on.pose == 0);

    // With both exclusions active, reset selects the first available favorite.
    cur_armor_rows = favorites = 1;
    version++;
    inv_pose_frame(&cpu);
    inv_pose_choose(0);
    inv_pose_frame(&cpu);
    CHECK(inv_pose_count() == 1 && inv_pose_now() == 1);
    CHECK(!strcmp(last_played, "ZGW_Selfie_SP_001"));
    favorites = 0;
    version++;
    inv_pose_frame(&cpu);
    CHECK(inv_pose_count() == 2 && inv_pose_now() == 0);
    CHECK(!locked);

    printf("inv_pose_test: %d/%d passed\n", checks - failures, checks);
    return failures != 0;
}
