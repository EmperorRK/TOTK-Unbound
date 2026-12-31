// People react to the Princess' New Clothes (runtime/zgw_clothes.c): which names count, on both games' registers.
//   clang -std=gnu11 -Iruntime tests/zgw_clothes_test.c -o <out>, then run it
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>

#include "../runtime/zgw_clothes.c"

static int wanted, switched = -1, switches;
int mods_code_patch_on(int code) { return assert(code == MOD_PATCH_NEW_CLOTHES), wanted; }
int rt_patch_set(const char *name) { return assert(!strcmp(name, "new_clothes")), 7; }
void rt_patch_switch(int set, int on) { assert(set == 7); switched = on, switches++; }
void rt_log(const char *f, ...) { (void)f; }

static uint64_t at(const char *s) { return (uint64_t)(uintptr_t)s; }

// What the game compares after the hook: is the worn piece the bare body?
static int bare(int game, const char *worn, const char *body) {
    Cpu c = {0};
    int w = game == 121 ? 9 : 10, b = game == 121 ? 10 : 9;
    c.x[w] = at(worn), c.x[b] = at(body);
    (game == 121 ? f_700472b7d0 : f_7003adf7d0)(&c);
    assert(c.x[b] == at(body));
    return !strcmp(text(c.x[w]), body);
}

static int series(int game, const char *asked, const char *has, const char *actor) {
    uint64_t object[8] = {0}, stack[2] = {at((const char *)object)};
    object[ACTOR_NAME / 8] = at(actor);
    Cpu c = {0};
    c.sp = at((const char *)stack), c.x[9] = at(asked), c.x[8] = at(has);
    (game == 121 ? f_700472b7e0 : f_7003adf7e0)(&c);
    assert(c.x[9] == at(asked));
    return !strcmp(text(c.x[8]), asked);
}

int main(void) {
    static const char U[] = "Armor_Default_Upper", L[] = "Armor_Default_Lower";
    for (int g = 121; g <= 143; g += 22) {
        assert(bare(g, U, U) && bare(g, L, L) && !bare(g, L, U));
        assert(bare(g, "Armor_DefaultNude_Upper", U) && bare(g, "Armor_DefaultNude4_Upper", U));
        assert(bare(g, "Armor_DefaultNude_Lower", L) && bare(g, "Armor_DefaultNude2_Lower", L));
        assert(!bare(g, "Armor_DefaultNude_Lower", U) && !bare(g, "Armor_DefaultNude_Upper", L));
        assert(!bare(g, "Armor_DefaultNude_RaulSkin_Upper", U) && !bare(g, "Armor_DefaultNude", U) && !bare(g, "", U));
        assert(!bare(g, "Armor_001_Upper", U) && !bare(g, "Armor_Default01_Upper", U));
        assert(series(g, "Naked", "DefaultNude", "Armor_DefaultNude_Upper") && series(g, "Naked", "", "Armor_DefaultNude3_Lower"));
        assert(series(g, "Naked", "Naked", U) && !series(g, "Naked", "Hylia", "Armor_001_Upper"));
        assert(!series(g, "Zora", "DefaultNude", "Armor_DefaultNude_Upper"));
        assert(!series(g, "Naked", "DefaultNude", "Armor_DefaultNude_Head"));
    }
    zgw_clothes_step();
    assert(switched == 0 && switches == 1);
    zgw_clothes_step();
    assert(switches == 1);
    wanted = 1, zgw_clothes_step();
    assert(switched == 1 && switches == 2);
    puts("zgw_clothes_test: passed");
}
