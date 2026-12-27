// clang -std=gnu11 -Iruntime tests/item_pouch_test.c -o build/item_pouch_test.exe
// Each subset of abilities followed by two ordinary key items, as on a newly loaded save.
#include "../runtime/item_pouch.c"

#include <assert.h>
#include <stdlib.h>

static unsigned unlocked;
static const char *const names[] = {"Obj_UltraHand", "Obj_OneTouchBond", "Obj_Tooreroof", "Obj_ReverseRecorder", "Obj_AutoBuilder"};
static const char *const keys[] = {"First", "Second"};

uint32_t game_flag_hash(const char *name) {
    assert(!strncmp(name, "IsGet.", 6));
    for (unsigned i = 0; i < 5; i++)
        if (!strcmp(name + 6, names[i])) return 1u << i;
    abort();
}
int game_flag_read_bool(uint64_t manager, uint32_t hash) {
    return manager ? (unlocked & hash) != 0 : -1;
}

enum { ELEMENT = 1, STRING, INTEGER };
uint64_t rt_call(Cpu *cpu, uint64_t fn, int n, ...) {
    va_list ap;
    va_start(ap, n);
    (void)va_arg(ap, uint64_t);
    uint64_t out = va_arg(ap, uint64_t), handle = va_arg(ap, uint64_t);
    (void)va_arg(ap, uint64_t);
    if (fn == ELEMENT) ST64(out, va_arg(ap, uint64_t));
    va_end(ap);
    if (fn == ELEMENT) return LD64(out) < 2;
    if (fn == STRING) ST64(out, (uintptr_t)keys[LD64(handle)]);
    else if (fn == INTEGER) ST32(out, 1);
    else abort();
    return 1;
}

uint64_t plat_now_ns(void) { return 1; }
void plat_mutex_lock(PlatMutex *m) {}
void plat_mutex_unlock(PlatMutex *m) {}
void rt_log(const char *fmt, ...) {}
const char *item_word(uint32_t hash) { return ""; }
int mem_guest_readable(uint64_t at, uint64_t bytes) { return 0; }

int main(void) {
    static ItemPouch p;
    ItemPouchGame g = {.element = ELEMENT, .get_string = STRING, .get_int = INTEGER, .mgr = 1};
    for (unlocked = 0; unlocked <= 32; unlocked++) {
        if (unlocked == 32) g.mgr = 0;
        item_pouch_want(-1);
        item_pouch_want(ITEM_KEY);
        item_pouch_read(NULL, &g);
        assert(item_pouch_snapshot(ITEM_KEY, &p));
        int at = 0;
        for (int i = 0; i < 5; i++) {
            if (!(unlocked & (1u << i))) continue;
            assert(p.item[at].slot == i && p.item[at].ability && !strcmp(p.item[at].actor, names[i]));
            at++;
        }
        assert(p.count == at + 2);
        for (int i = 0; i < 2; i++)
            assert(p.item[at + i].slot == 5 + i && !p.item[at + i].ability && !strcmp(p.item[at + i].actor, keys[i]));
    }
    puts("Key Items passed all 32 ability combinations and an unavailable flag table");
}
