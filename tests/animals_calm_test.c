// Synthetic receivers, no game data. Compile with -Iruntime and the build's layout.h.
#include "../runtime/animals_calm.c"
#include <assert.h>
#include <stdio.h>

const int rt_game_version = 121;
static int enabled, walks, skip_dog;
static uint64_t now;
static uint32_t rows[NROWS];
static uint64_t dog[16], other[16], bug[16], owner[70], mod_owner[70], senses[5][8];

int cfg_bool(const char *name) { assert(!strcmp(name, "TOTK_CHEAT_ANIMALS")); return enabled; }
int plat_mutex_trylock(PlatMutex *m) { (void)m; return 1; }
void plat_mutex_unlock(PlatMutex *m) { (void)m; }
uint64_t plat_now_ns(void) { return now; }
void rt_log(const char *fmt, ...) { (void)fmt; }
int mem_guest_readable(uint64_t a, uint64_t n) { (void)n; return a != 0; }
void actors_each_part(int offset, void (*each)(uint64_t)) {
    assert(offset == PART_RECEIVER);
    walks++;
    if (!skip_dog) each((uintptr_t)dog);
    each((uintptr_t)other);
    each((uintptr_t)bug);
}

int main(void) {
    g_state = 1;
    g_link = 3;
    for (int i = 0; i < NROWS; i++) {
        g_at[i] = (uintptr_t)&rows[i];
        g_have[i] = 1;
        g_row[i] = i;
        rows[i] = g_mask[i] = (4u << i) | (i == CAPTURABLE || i == DONGO ? 1u : 3u);
    }
    rows[DOG_ALIAS] = g_mask[DOG_ALIAS] = rows[PREY];
    owner[ACTOR_NAME / 8] = mod_owner[ACTOR_NAME / 8] = (uintptr_t)"Animal_Dog_A";
    owner[ACTOR_ID / 8] = 10;
    mod_owner[ACTOR_ID / 8] = 11;
    dog[PART_OWNER / 8] = (uintptr_t)owner;
    other[PART_OWNER / 8] = (uintptr_t)mod_owner;
    dog[RECEIVER_ROW / 8] = PREY;
    other[RECEIVER_ROW / 8] = DOG_ALIAS;
    bug[RECEIVER_ROW / 8] = CAPTURABLE;
    for (int i = 0; i < 5; i++) {
        bug[RECEIVER_SENSES / 8 + i] = (uintptr_t)senses[i];
        senses[i][SENSE_MASK / 8] = rows[CAPTURABLE];
    }
    animals_calm_guest();
    assert(!walks);
    enabled = 1;
    animals_calm_guest();
    assert(walks == 1 && dog[RECEIVER_ROW / 8] == DOG_ALIAS);
    assert(rows[PREY_SIGHT] == g_mask[PREY_SIGHT] && rows[CAPTURABLE] == g_mask[CAPTURABLE]);
    assert(rows[DONGO] == (g_mask[DONGO] & ~1u));
    for (int i = 0; i < 5; i++)
        assert(senses[i][SENSE_MASK / 8] == (rows[CAPTURABLE] & (i == 0 || i == 3 ? ~0u : ~1u)));
    skip_dog = 1;
    now += WALK_NS;
    animals_calm_guest();
    skip_dog = enabled = 0;
    animals_calm_guest();
    assert(dog[RECEIVER_ROW / 8] == PREY && other[RECEIVER_ROW / 8] == DOG_ALIAS);
    for (int i = 0; i < NROWS; i++) assert(rows[i] == g_mask[i]);
    for (int i = 0; i < 5; i++) assert(senses[i][SENSE_MASK / 8] == rows[CAPTURABLE]);
    now += WALK_NS;
    animals_calm_guest();
    assert(walks == 3);
    puts("animals_calm_test: passed");
}
