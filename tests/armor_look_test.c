// The armor look's rules (runtime/armor_look.c) against a fake Link: clang -std=gnu11 -Iruntime tests/armor_look_test.c
// -o <out> && <out> <scratch folder>. Opens no game and reads no game files.
//
// The fake keeps the actor on each slot. A slot asked for lands two frames later, and then the clothes are added up as
// the game does: from what is on. So a look that is counted, or worn clothes that are lost, shows in the totals.
#include "../runtime/armor_look.c"

#include <stdarg.h>

enum { EQUIP = 1, REREAD = 2 };
static int setting = 1, fails, checks;
static struct { uint8_t b[0x4700]; } link_a, link_b, *eu = &link_a;
static Cpu cpu;
static RtConfig config;
static char on[3][64], save[3][64];   // the actors on the slots; what the save says he wears
static int dyes[3], pending[3], equips;
static char known_costume[4][64];
static int insisted;   // the game put a costume back on

const RtConfig *rt_config(void) { return &config; }
void plat_mutex_lock(PlatMutex *m) { (void)m; }
void plat_mutex_unlock(PlatMutex *m) { (void)m; }
int cfg_bool(const char *name) { return !strcmp(name, "TOTK_ARMOR_LOOK") && setting; }
void rt_log(const char *f, ...) { (void)f; }
static int deleted = -1;
int armor_pouch_snapshot(ArmorPouch *out) {
    *out = (ArmorPouch){.count = 3, .capacity = 9, .entry = {2, 5, 7}, .worn_entry = {2, -1, 7}};
    strcpy(out->actor[0], "A_Head"), strcpy(out->actor[1], "A_Head"), strcpy(out->actor[2], "B_Lower");
    return 1;
}
void armor_pouch_delete(int entry, const char *expected) { (void)expected; deleted = entry; }
int armor_preview_is_costume(const char *actor) {
    for (int i = 0; i < 4; i++)
        if (*actor && !strcmp(known_costume[i], actor)) return 1;
    return 0;
}
void armor_preview_learn_costume(const char *actor) {
    static int n;
    if (!armor_preview_is_costume(actor)) snprintf(known_costume[n++ % 4], 64, "%s", actor);
}

#define CHECK(ok, what) (checks++, (ok) ? (void)0 : (void)(fails++, printf("FAIL line %d: %s\n", __LINE__, what)))

static int worth(const char *a) { return !strncmp(a, "Armor_Default", 13) || !strcmp(a, "Armor_999_Head") ? 0 : a[0] - 'A' + 1; }
static int32_t defense(void) { return *(int32_t *)(void *)(eu->b + EU_DEFENSE); }
static int32_t effect(void) { return *(int32_t *)(void *)(eu->b + EU_EFFECTS); }
static int bonus(void) { return (int)(atomic_load(flags_of((uint64_t)(uintptr_t)eu)) & EU_HAS_BONUS); }

static void add_up(void) {
    int32_t d = 0;
    for (int p = 0; p < 3; p++) d += worth(on[p]);
    *(int32_t *)(void *)(eu->b + EU_DEFENSE) = d;
    *(int32_t *)(void *)(eu->b + EU_EFFECTS) = 100 * worth(on[0]);
    _Atomic uint64_t *f = flags_of((uint64_t)(uintptr_t)eu);
    if (on[0][0] == on[1][0] && on[1][0] == on[2][0]) atomic_fetch_or(f, EU_HAS_BONUS);
    else atomic_fetch_and(f, ~EU_HAS_BONUS);
    totals_made((uint64_t)(uintptr_t)eu);
}

static void put(int p, const char *actor, int dye) {
    snprintf(on[p], sizeof on[p], "%s", actor);
    dyes[p] = dye;
    pending[p] = 2;
    *(int32_t *)(void *)(eu->b + EU_SLOT_STATE + 8 * (SLOT_HEAD + p)) = 1;
}

static void game_equip(int part, const char *actor, int dye, int bare) {
    const char *text = actor;
    const uint64_t x[6] = {(uint64_t)(uintptr_t)eu, (uint64_t)(SLOT_HEAD + part), (uint64_t)(uintptr_t)&text,
                           (uint32_t)dye, (uint64_t)bare, 1};
    equips++;
    equip_seen(x);
    _Atomic uint64_t *f = flags_of(x[0]);
    atomic_fetch_and(f, ~EU_COSTUME);
    put(part, actor, dye);
    if (strstr(actor, "Costume")) {   // it dresses all three
        for (int p = 0; p < 3; p++) put(p, actor, dye);
        atomic_fetch_or(f, EU_COSTUME);
    }
}

static void reread(int p) {
    static const char *const none[3] = {"Armor_999_Head", "Armor_Default_Upper", "Armor_Default_Lower"};
    if (p && atomic_load(flags_of((uint64_t)(uintptr_t)eu)) & EU_COSTUME) return;
    game_equip(p, save[p][0] ? save[p] : none[p], save[p][0] ? 3 : -1, !save[p][0]);
}

uint64_t rt_call(Cpu *c, uint64_t fn, int n, ...) {
    (void)c;
    va_list a;
    va_start(a, n);
    uint64_t v[8] = {0};
    for (int i = 0; i < n; i++) v[i] = va_arg(a, uint64_t);
    va_end(a);
    if (fn == REREAD) reread((int)v[1] - SLOT_HEAD);
    else game_equip((int)v[1] - SLOT_HEAD, *(const char **)(uintptr_t)v[2], (int32_t)v[3], (int)v[4]);
    return 1;
}

static void frames(int n) {
    const ArmorLookGame g = {EQUIP, REREAD, (uint64_t)(uintptr_t)eu};
    while (n--) {
        int landed_now = 0;
        for (int p = 0; p < 3; p++)
            if (pending[p] && !--pending[p])
                landed_now = 1, *(int32_t *)(void *)(eu->b + EU_SLOT_STATE + 8 * (SLOT_HEAD + p)) = 0;
        if (landed_now && !pending[0] && !pending[1] && !pending[2]) add_up();
        armor_look_step(&cpu, &g);
        // another piece on the worn costume's own part: the game puts the costume on again once that has landed
        for (int p = 0; p < 3; p++)
            if ((strstr(save[p], "Costume") || strstr(save[p], "Stubborn")) && strcmp(on[p], save[p]) && !pending[p]) insisted++, reread(p);
        atomic_fetch_and(flags_of(g.eu), ~EU_COSTUME);   // the game clears it every frame
    }
}

static void wear(const char *head, const char *upper, const char *lower) {
    const char *w[3] = {head, upper, lower};
    for (int p = 0; p < 3; p++) snprintf(save[p], sizeof save[p], "%s", w[p]), reread(p);
}

static int shows(const char *head, const char *upper, const char *lower) {
    if (!strcmp(on[0], head) && !strcmp(on[1], upper) && !strcmp(on[2], lower)) return 1;
    printf("     Link shows %s, %s, %s\n", on[0], on[1], on[2]);
    return 0;
}

int main(int argc, char **argv) {
    config.profile = argc > 1 ? argv[1] : ".";
    remove(file_path());
    wear("A_Head", "A_Upper", "A_Lower");
    frames(200);
    CHECK(shows("A_Head", "A_Upper", "A_Lower") && defense() == 3 && bonus() && !armor_look_held(), "without a look nothing changes");
    CHECK(!armor_look_wanted(), "no look is wanted");

    int before = equips;
    armor_look_set(0, "Z_Head", 5);
    CHECK(armor_look_wanted(), "a picked look is wanted");
    frames(100);
    CHECK(shows("Z_Head", "A_Upper", "A_Lower") && dyes[0] == 5, "the look goes on in its dye");
    CHECK(equips == before + 1, "with one call, and it stays on");
    CHECK(defense() == 3 && effect() == 100 && bonus(), "defense, effects and the set bonus stay the worn piece's");
    CHECK(armor_look_held(), "the look is held");

    armor_look_set(1, ARMOR_LOOK_BARE, -1);
    frames(100);
    CHECK(shows("Z_Head", "Armor_Default_Upper", "A_Lower") && defense() == 3 && bonus(), "a bare part keeps the defense");

    wear("B_Head", "C_Upper", "A_Lower");
    frames(1);
    frames(100);
    CHECK(shows("Z_Head", "Armor_Default_Upper", "A_Lower") && defense() == 6 && effect() == 200 && !bonus(),
          "other armor under the look: the totals are its own");

    // an event dresses one part, and the save does not say so
    game_equip(2, "E_Lower", 1, 0);
    frames(100);
    CHECK(shows("Z_Head", "Armor_Default_Upper", "E_Lower") && defense() == 10, "an event's clothes stay on where no look is");
    armor_look_set(0, "", 0);
    frames(100);
    CHECK(shows("B_Head", "Armor_Default_Upper", "E_Lower") && dyes[0] == 3 && defense() == 10, "one look off, in the worn dye again");
    armor_look_set(1, "", 0);
    frames(100);
    CHECK(shows("B_Head", "C_Upper", "E_Lower") && defense() == 10 && !armor_look_held(), "all off: the clothes the game put on last");

    // a worn costume, which leaves the other two parts empty in the save
    wear("D_Costume_Head", "", "");
    armor_look_set(1, "Y_Upper", -1);
    frames(100);
    CHECK(shows("D_Costume_Head", "Y_Upper", "D_Costume_Head") && defense() == 12, "a look over a part of a worn costume");
    CHECK(!insisted, "whose own part is left alone");
    armor_look_set(0, "Y_Head", -1);
    frames(100);
    CHECK(shows("D_Costume_Head", "Y_Upper", "D_Costume_Head") && !insisted, "also when that part has a look");
    armor_look_set(0, "", 0);
    armor_look_set(1, "", 0);
    frames(100);
    CHECK(shows("D_Costume_Head", "D_Costume_Head", "D_Costume_Head") && defense() == 12, "the costume is whole again");

    wear("A_Head", "A_Upper", "");
    armor_look_set(0, "X_Costume_Head", -1);
    armor_look_set(2, "W_Lower", -1);
    frames(100);
    CHECK(shows("X_Costume_Head", "X_Costume_Head", "X_Costume_Head") && defense() == 2, "a costume as the look covers all parts");
    CHECK(armor_preview_is_costume("X_Costume_Head"), "and is known as one");
    // a piece the game puts back that is no costume: two tries, then it stays
    wear("F_Stubborn_Head", "A_Upper", "A_Lower");
    armor_look_set(0, "Z_Head", -1);
    armor_look_set(2, "", 0);
    frames(600);
    CHECK(shows("F_Stubborn_Head", "A_Upper", "A_Lower") && insisted == 2 && defense() == 8, "the game's own piece wins after two tries");
    wear("B_Head", "A_Upper", "");
    frames(100);
    CHECK(shows("Z_Head", "A_Upper", "Armor_Default_Lower"), "and other clothes take the look again");
    wear("A_Head", "A_Upper", "");
    armor_look_set(0, "X_Costume_Head", -1);
    armor_look_set(2, "W_Lower", -1);
    frames(100);
    setting = 0;
    CHECK(!armor_look_wanted() && armor_look_held(), "switched off, but still on Link");
    frames(100);
    CHECK(shows("A_Head", "A_Upper", "Armor_Default_Lower") && !armor_look_held() && defense() == 2, "the setting off brings the worn clothes back");
    setting = 1;
    frames(100);
    CHECK(shows("X_Costume_Head", "X_Costume_Head", "X_Costume_Head"), "and on again the look");

    // a save loads: another EquipmentUser, which the game dresses before it is known here
    armor_look_set(0, "Z_Head", -1);
    armor_look_set(2, "", 0);
    eu = &link_b;
    memset(pending, 0, sizeof pending);
    wear("B_Head", "B_Upper", "B_Lower");
    frames(100);
    CHECK(shows("Z_Head", "B_Upper", "B_Lower") && defense() == 6 && bonus(), "after a load the look goes on by itself");
    wear("B_Head", "B_Upper", "A_Lower");
    frames(100);
    CHECK(shows("Z_Head", "B_Upper", "A_Lower") && defense() == 5 && !bonus(), "and follows a change after it");

    // no world: nothing is touched
    const ArmorLookGame none = {EQUIP, REREAD, 0};
    before = equips;
    for (int i = 0; i < 100; i++) armor_look_step(&cpu, &none);
    CHECK(equips == before && !armor_look_held(), "without a loaded world nothing is called");

    // the file
    armor_look_set(1, ARMOR_LOOK_BARE, 0);
    loaded = 0, memset(&wish, 0, sizeof wish);
    ArmorLook l;
    armor_look_get(&l);
    CHECK(!strcmp(l.actor[0], "Z_Head") && l.dye[0] == -1 && !strcmp(l.actor[1], "-") && !l.actor[2][0], "the looks are kept in the profile");
    CHECK(armor_look_command("look head Q_Head 4") && armor_look_command("look body worn") && !armor_look_command("look tail Q"),
          "a script's looks");
    armor_look_get(&l);
    CHECK(!strcmp(l.actor[0], "Q_Head") && l.dye[0] == 4 && !l.actor[1][0], "are set");
    CHECK(armor_look_command("delete A_Head") && deleted == 5, "a script takes the copy Link does not wear");
    CHECK(armor_look_command("delete B_Lower") && deleted == 7 && !armor_look_command("delete C_Upper"), "else the one there is");

    // where the worn copies are after a piece was taken out: A B B C, the second B worn
    const char hole[5][ARMOR_ACTOR] = {"", "B", "B", "C", ""}, closed[5][ARMOR_ACTOR] = {"B", "B", "C", "", ""};
    CHECK(armor_moved_to(hole, 5, 2, 0, "B") == 2, "a hole moves nothing");
    CHECK(armor_moved_to(closed, 5, 2, 0, "B") == 1, "a closed list moves the same copy up, not its twin");
    CHECK(armor_moved_to(closed, 5, 0, 3, "B") == 0, "what comes before the piece stays");
    const char last[3][ARMOR_ACTOR] = {"A", "B", ""}, sorted[4][ARMOR_ACTOR] = {"C", "A", "B", ""};
    CHECK(armor_moved_to(last, 3, 1, 2, "B") == 1, "nor does the last one's removal move anything");
    CHECK(armor_moved_to(sorted, 4, 0, 3, "A") == 1 && armor_moved_to(sorted, 4, 0, 3, "D") == -1, "a sorted list is searched");
    remove(file_path());
    printf("armor look: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
