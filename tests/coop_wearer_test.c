// Whose clothes a piece is (coop_actors.c, coop_wearer_part), on made-up actors. ZGW's colours of another player's figure go by it. No game.
// clang -std=gnu2x -Iruntime tests/coop_wearer_test.c
#include <assert.h>
#include <stdio.h>
#include "../runtime/coop_actors.c"
const int rt_game_version = 143;
#ifdef _WIN32
#include <windows.h>
static void *low_memory(size_t n) { return VirtualAlloc((void *)0x2000000000ull, n, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE); }
#else
#include <sys/mman.h>
static void *low_memory(size_t n) { return mmap((void *)0x2000000000ull, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); }
#endif

int plat_mem_read(uint64_t at, void *out, size_t n) { return memcpy(out, (const void *)(uintptr_t)at, n), 1; }
void mem_thaw(uint64_t at, size_t n) { (void)at, (void)n; }
int64_t frame_step_world_us(void) { return 0; }
uint64_t game_player_actor(void) { return 0; }
uint64_t plat_now_ns(void) { return 0; }
void plat_yield(void) {}

typedef struct {   // an actor, its table of parts, and the parts and links the test needs
    _Alignas(8) uint8_t actor[0x400], parts[0x500], piece[0x100], worn[0x500], data[0x80];
} Actor;
static struct { Actor link, figure[2], clothes[4]; char names[4096]; } *all;   // where the game's objects can be: coop_object asks
#define link all->link
#define figure all->figure
#define clothes all->clothes
#define AT(p) ((uint64_t)(uintptr_t)(p))
static void put64(uint8_t *at, uint64_t v) { memcpy(at, &v, 8); }
static void put32(uint8_t *at, uint32_t v) { memcpy(at, &v, 4); }

static void make(Actor *a, const char *name, uint32_t id) {
    static size_t used;
    char *own = all->names + used;   // names are looked for there too
    used += strlen(name) + 1, assert(used <= sizeof all->names), strcpy(own, name);
    memset(a, 0, sizeof *a);
    put32(a->actor + 0x10, id), put64(a->actor + 0x1a8, AT(a->data)), put64(a->actor + NAME_AT, AT(own)), put64(a->actor + PARTS_AT, AT(a->parts));
    put64(a->parts + COOP_PART_WORN, AT(a->worn)), put64(a->data + 0x40, AT(a->actor)), put32(a->data + 0x48, id);
}
static void link_to(uint8_t *at, Actor *to, uint32_t id) { put64(at + 8, AT(to->data)), put32(at + 16, id); }
static void owned(Actor *a, Actor *by, uint32_t id) { put64(a->parts + COOP_PART_BIND, AT(a->piece)), link_to(a->piece + 0x70, by, id); }

int main(void) {
    all = low_memory(sizeof *all);
    if (!all || !coop_object(AT(link.actor))) return puts("cannot run: the test's memory is not where the game's objects can be"), 1;
    make(&link, "Player", 1), make(&figure[0], "CoopPeer_link", 2), make(&figure[1], "CoopPeer_link", 3);
    uint64_t who[4] = {AT(figure[0].actor), 0, AT(figure[1].actor), 0};
    assert(coop_wearer_part(who[0], who, 4) == 3 && coop_wearer_part(who[2], who, 4) == 4 * 2 + 3);
    assert(coop_wearer_part(AT(link.actor), who, 4) == -1 && coop_wearer_part(0, who, 4) == -1);

    // both wear the same piece: only the wearer tells them apart. Nothing is in a figure's places yet, as on a piece's first frame.
    make(&clothes[0], "Armor_002_Head", 10), owned(&clothes[0], &figure[1], 3);
    make(&clothes[1], "Armor_002_Head", 11), owned(&clothes[1], &link, 1);
    make(&clothes[2], "Armor_Default_Upper", 12), owned(&clothes[2], &figure[0], 2);
    make(&clothes[3], "Armor_10442_Lower", 13), owned(&clothes[3], &figure[0], 2);
    assert(coop_wearer_part(AT(clothes[0].actor), who, 4) == 4 * 2 && coop_wearer_part(AT(clothes[1].actor), who, 4) == -1);
    assert(coop_wearer_part(AT(clothes[2].actor), who, 4) == 1 && coop_wearer_part(AT(clothes[3].actor), who, 4) == 2);
    assert(coop_hangs_from(AT(clothes[1].actor)) == AT(link.actor));

    owned(&clothes[0], &figure[1], 99);   // its wearer is gone, another actor has the address since
    assert(coop_wearer_part(AT(clothes[0].actor), who, 4) == -1);
    uint64_t none[4] = {0};
    assert(coop_wearer_part(AT(clothes[2].actor), none, 4) == -1);
    static const char *const kOther[] = {"Armor_Default_Extra_00", "PlayerRaulHand", "Weapon_Sword_Head", "Accessory_Battery"};
    for (int i = 0; i < 4; i++) make(&clothes[0], kOther[i], 14), owned(&clothes[0], &figure[0], 2), assert(coop_wearer_part(AT(clothes[0].actor), who, 4) == -1);

    char on[3][48];
    make(&clothes[0], "Armor_002_Head", 10);
    link_to(link.worn + 0xe0, &clothes[0], 10), link_to(link.worn + 0xe0 + 0x18 * 5, &clothes[3], 13), link_to(link.worn + 0xe0 + 0x18 * 7, &clothes[2], 1);
    assert(coop_clothes_of(AT(link.actor), on) == 2 && !strcmp(on[0], "Armor_002_Head") && !*on[1] && !strcmp(on[2], "Armor_10442_Lower"));
    puts("whose clothes: ok");
    return 0;
}
