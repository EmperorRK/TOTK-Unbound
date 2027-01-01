// The achievements' rules (runtime/achievements.c, achievements_defs.c) against a made-up game, and the lines for
// RecompLauncher over a real pipe or socket. python tests/achievements_check.py builds and runs it.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "achievements.h"
#include "achievements_hashes.h"
#include "cfg.h"
#include "coop_game.h"
#include "game_flags.h"
#include "host.h"
#include "modules.h"
#include "spawner.h"

static int failed;
#define CHECK(x) do { if (!(x)) printf("line %d: %s\n", __LINE__, #x), failed = 1; } while (0)

// ---- a game: values by type and hash
static struct { char type; uint32_t hash, v; } game[2048];
static int values;
static bool read_game(char type, uint32_t hash, uint32_t *bits) {
    for (int i = 0; i < values; i++)
        if (game[i].type == type && game[i].hash == hash) return *bits = game[i].v, true;
    return false;
}
static void put(char type, uint32_t hash, uint32_t v) {
    for (int i = 0; i < values; i++)
        if (game[i].type == type && game[i].hash == hash) { game[i].v = v; return; }
    game[values].type = type, game[values].hash = hash, game[values++].v = v;
}
static void flag(const char *name, uint32_t v) { put('B', game_flag_hash(name), v); }

static int find(const char *id) {
    for (int i = 0; i < ach_count; i++) if (!strcmp(ach_defs[i].id, id)) return i;
    printf("no achievement %s\n", id);
    exit(1);
}
static AchState state(const char *id) { AchState s; ach_state(find(id), &s); return s; }
static int notes(AchNoteKind kind, int *last) {   // takes them all
    int n = 0;
    for (AchNote a; ach_note_take(&a); free(a.icon)) if (a.kind == kind) n++, *last = a.n;
    return n;
}
static void forget(const char *empty) {   // a new player
    FILE *f = fopen(empty, "w");
    for (int i = 0; i < ach_count; i++) fprintf(f, "%s 0\n", ach_defs[i].id);
    fclose(f);
    ach_file_read(empty);
    ach_look_afresh();
    values = 0;
}

static void rules(const char *file) {
    int last = -1;
    // The prologue, with all hearts, counts for nothing
    put('I', game_flag_hash("PlayerStatus.MaxLife"), 120);
    CHECK(!ach_look(read_game, false, 100) && ach_unlocked() == 0);

    // What a save has at the first look is found, without news
    flag("IsGet.Obj_OneTouchBond", 1);
    flag("IsGet.Parasail", 1);
    put('I', game_flag_hash("PlayerStatus.MaxLife"), 24);
    CHECK(ach_look(read_game, false, 100) && ach_unlocked() == 2 && state("paraglider").found);
    CHECK(notes(ACH_NOTE_FOUND, &last) == 1 && last == 2);
    CHECK(state("hearts_20").progress == 6 && !state("hearts_20").at);

    // Reached while playing is news, once
    flag("IsGet.Obj_ReverseRecorder", 1);
    CHECK(ach_look(read_game, false, 200) && state("recall").at == 200 && !state("recall").found);
    CHECK(notes(ACH_NOTE_UNLOCKED, &last) == 1 && last == find("recall"));
    CHECK(!ach_look(read_game, false, 300) && notes(ACH_NOTE_UNLOCKED, &last) == 0 && state("recall").at == 200);

    // Another autosave of the same game gives nothing twice, and an older one takes nothing away
    ach_look_afresh();
    CHECK(!ach_look(read_game, false, 300));
    flag("IsGet.Obj_ReverseRecorder", 0);
    ach_look_afresh();
    CHECK(!ach_look(read_game, false, 300) && state("recall").at == 200);
    flag("IsGet.Obj_ReverseRecorder", 1);
    CHECK(!ach_look(read_game, false, 300) && notes(ACH_NOTE_UNLOCKED, &last) == 0);

    // Reached with a cheat: held when the cheat goes off, after a load and in the file; honestly reached, it unlocks
    flag("IsGet.Weapon_Shield_030", 1);
    CHECK(ach_look(read_game, true, 400) && state("hylian_shield").held && !state("hylian_shield").at);
    CHECK(!ach_look(read_game, false, 400) && !state("hylian_shield").at);
    ach_look_afresh();
    CHECK(!ach_look(read_game, false, 400) && !state("hylian_shield").at);
    CHECK(ach_file_write(file));
    forget(file);
    CHECK(ach_unlocked() == 0);

    // The file brings everything back (written again by hand: forget used the same one)
    FILE *f = fopen(file, "w");
    fprintf(f, "# a comment\nrecall 200\nparaglider 100 found\nhylian_shield held\nnot_ours 5\nbroken\n");
    fclose(f);
    CHECK(ach_file_read(file) && ach_unlocked() == 2 && state("recall").at == 200 && state("paraglider").found && state("hylian_shield").held);
    CHECK(ach_file_write(file) && ach_file_read(file) && ach_unlocked() == 2 && state("hylian_shield").held);
    CHECK(ach_file_read("no/such/folder/file") && !ach_file_write("no/such/folder/file"));
    flag("IsGet.Obj_OneTouchBond", 1);
    flag("IsGet.Weapon_Shield_030", 0);
    ach_look(read_game, false, 500);
    flag("IsGet.Weapon_Shield_030", 1);
    CHECK(ach_look(read_game, false, 500) && state("hylian_shield").at == 500 && !state("hylian_shield").held);
    notes(ACH_NOTE_UNLOCKED, &last);

    // A cheat at the first look proves nothing: it waits until the cheat is off
    forget(file);
    flag("IsGet.Obj_OneTouchBond", 1);
    CHECK(!ach_look(read_game, true, 600) && !state("ultrahand").at && !state("ultrahand").held);
    CHECK(ach_look(read_game, false, 600) && state("ultrahand").at);
}

static void counting(const char *file) {
    int last;
    forget(file);
    flag("IsGet.Obj_OneTouchBond", 1);
    for (int i = 0; i < 25; i++) {
        char name[64];
        snprintf(name, sizeof name, "DungeonState.Dungeon%03d", i * 6);
        put('E', game_flag_hash(name), game_flag_hash("Clear"));
    }
    for (int i = 0; i < 3; i++) put('E', game_flag_hash((const char *[]){"ArrivalPointState.CheckPoint000", "ArrivalPointState.CheckPoint001", "ArrivalPointState.CheckPoint147"}[i]), game_flag_hash("Open"));
    for (int i = 0; i < 6; i++) put('B', kKorokAlone[i], 1);
    put('E', kKorokCarried[0], game_flag_hash("NotClear"));
    put('E', kKorokCarried[1], game_flag_hash("Clear"));
    put('E', kKorokCarried[2], game_flag_hash("Clear"));
    put('E', kCompendium[0], game_flag_hash("Unopened"));
    put('E', kCompendium[1], game_flag_hash("TakePhoto"));
    put('E', kCompendium[2], game_flag_hash("Buy"));
    put('I', game_flag_hash("DefeatedEnemyNum.Enemy_Golem_Middle"), 12);
    put('I', game_flag_hash("DefeatedEnemyNum.Enemy_Giant_Senior"), 7);
    put('I', game_flag_hash("DefeatedEnemyNum.Enemy_Sandworm"), 1);
    put('I', game_flag_hash("DefeatedEnemyNum.Enemy_Lynel_Middle"), (uint32_t)-4);
    float stamina = 1200, energy = 48000;
    uint32_t v;
    memcpy(&v, &stamina, 4), put('F', game_flag_hash("PlayerStatus.MaxStamina"), v);
    memcpy(&v, &energy, 4), put('F', game_flag_hash("PlayerStatus.MaxEnergy"), v);
    ach_look(read_game, false, 1);
    CHECK(state("shrine_4").at && state("shrine_25").at && !state("shrine_75").at && state("shrine_75").progress == 25);
    CHECK(state("lightroot_10").progress == 3 && state("korok_10").at && state("korok_100").progress == 10);
    CHECK(state("compendium_100").progress == 2 && state("talus_hinox_molduga").at && state("lynel_hunter").progress == 0);
    CHECK(state("stamina_max").progress == 6 && !state("stamina_max").at && state("battery_max").at);
    notes(ACH_NOTE_FOUND, &last);
    // Every other one unlocked, but not the two extras: the last one follows, as news
    FILE *f = fopen(file, "w");
    for (int i = 0; i < ach_count; i++)
        if (ach_defs[i].kind != ACH_ALL && !ach_defs[i].extra && strcmp(ach_defs[i].id, "recall")) fprintf(f, "%s 1\n", ach_defs[i].id);
    fclose(f);
    ach_file_read(file);
    CHECK(!ach_look(read_game, false, 2) && state("legend_of_kingdom").progress == ach_target(find("legend_of_kingdom")) - 1);
    flag("IsGet.Obj_ReverseRecorder", 1);
    CHECK(ach_look(read_game, false, 3) && state("legend_of_kingdom").at == 3 && notes(ACH_NOTE_UNLOCKED, &last) == 2 &&
          last == find("legend_of_kingdom"));
}

// ---- the rewards, with a spawner that answers as told
static const char *gift, *granted;   // granted: the last one asked for, kept over the looks
static int gift_answer, gifts;
int spawner_gift(const char *actor) { gift = granted = actor; return gifts++, 1; }
int spawner_gift_answer(void) {
    char name[80];
    const int code = gift_answer;
    gift_answer = SPAWN_NONE;
    if (code == SPAWN_GIVEN) snprintf(name, sizeof name, "IsGet.%s", granted), flag(name, 1);   // as the game does
    return code;
}
void spawner_gift_forget(void) { gift = NULL, gift_answer = SPAWN_NONE; }
static bool asks_for(const char *actor, int answer) {   // one look: this item or, with NULL, none
    gift = NULL;
    ach_rewards_look(read_game);
    const bool right = actor ? gift && !strcmp(gift, actor) : !gift;
    if (!right) printf("asked for %s, not %s\n", gift ? gift : "nothing", actor ? actor : "nothing");
    gift_answer = answer;
    return right;
}
static void no_items(void) {
    for (int i = 0; i < ach_count; i++)
        for (const char *const *item = ach_reward(i); *item; item++) {
            char name[80];
            snprintf(name, sizeof name, "IsGet.%s", *item), flag(name, 0);
        }
}
static void drain(void) { for (AchNote a; ach_note_take(&a);) free(a.icon); }

static void rewards(const char *file) {
    int last = -1, n = 0, items = 0;
    for (int i = 0; i < ach_count; i++) {   // the list: none twice
        n += ach_reward(i)[0] != NULL;
        for (const char *const *a = ach_reward(i); *a; a++, items++)
            for (int k = 0; k <= i; k++)
                for (const char *const *b = ach_reward(k); *b; b++) CHECK(a == b || strcmp(*a, *b));
    }
    CHECK(n == 35 && items == 55);

    forget(file), ach_rewards_afresh(), drain(), no_items();
    flag("IsGet.Obj_OneTouchBond", 1);
    ach_look(read_game, false, 1);
    CHECK(asks_for(NULL, 0));
    // Reached while playing: both items, one after the other, then one line
    flag("IsGet.Obj_SageSoul_Rito", 1);
    ach_look(read_game, false, 2);
    CHECK(state("temple_wind").at == 2);
    drain();
    CHECK(asks_for("Armor_182_Head", SPAWN_NONE));
    CHECK(asks_for(NULL, SPAWN_NO_SAVE));                  // no answer yet: nothing else is asked for
    CHECK(asks_for("Armor_182_Head", SPAWN_GIVEN));        // not now: asked again
    CHECK(asks_for("Obj_SubstituteCloth_30", SPAWN_GIVEN));
    CHECK(asks_for(NULL, 0));
    AchNote told;
    CHECK(ach_note_take(&told) && told.kind == ACH_NOTE_REWARD && told.n == find("temple_wind") && told.items == 3);
    free(told.icon);
    CHECK(!ach_note_take(&told));
    // One of the two was there already: the line names only the other
    flag("IsGet.Obj_SubstituteCloth_31", 1), flag("IsGet.Obj_SageSoul_Zora", 1);
    ach_look(read_game, false, 2), drain();
    CHECK(asks_for("Armor_181_Head", SPAWN_GIVEN) && asks_for(NULL, 0));
    CHECK(ach_note_take(&told) && told.kind == ACH_NOTE_REWARD && told.n == find("temple_water") && told.items == 1);
    free(told.icon);
    gifts = 0;
    for (int i = 0; i < 5; i++) ach_rewards_look(read_game);
    CHECK(!gifts);

    // An older save without them gets them again; they were in it already, one line says how many
    flag("IsGet.Armor_182_Head", 0), flag("IsGet.Obj_SubstituteCloth_30", 0);
    ach_look_afresh(), ach_rewards_afresh();
    CHECK(asks_for(NULL, 0));                              // not before a look at it
    ach_look(read_game, false, 3);
    CHECK(asks_for("Armor_182_Head", SPAWN_GIVEN) && asks_for("Obj_SubstituteCloth_30", SPAWN_GIVEN) && asks_for(NULL, 0));
    drain();

    // Another playthrough in the same profile, which has not been there: nothing
    flag("IsGet.Obj_SageSoul_Rito", 0), flag("IsGet.Armor_182_Head", 0), flag("IsGet.Obj_SubstituteCloth_30", 0);
    ach_look_afresh(), ach_rewards_afresh(), ach_look(read_game, false, 4);
    CHECK(state("temple_wind").at && asks_for(NULL, 0));

    // What a save had at the first look: how many items, in one line. No room: one chest at a time, the rest goes on
    forget(file), ach_rewards_afresh(), drain(), no_items();
    flag("IsGet.Obj_OneTouchBond", 1), flag("IsGet.Weapon_Shield_030", 1);
    put('I', game_flag_hash("PlayerStatus.MaxLife"), 80), put('I', game_flag_hash("DefeatedEnemyNum.Enemy_Drake_Fire"), 1);
    flag("Tribune_AllClear", 1);
    no_items();
    ach_look(read_game, false, 5);
    drain();
    CHECK(asks_for("Obj_SubstituteCloth_36", SPAWN_GIVEN));
    CHECK(asks_for("Weapon_Bow_072", SPAWN_FULL));
    CHECK(asks_for(NULL, 0) && asks_for(NULL, 0));         // the shield and the boomerang wait for the chest
    CHECK(notes(ACH_NOTE_CHEST, &last) == 1 && last == find("gleeok_first"));
    flag("IsGet.Weapon_Bow_072", 1);                       // taken out
    CHECK(asks_for("Weapon_Shield_057", SPAWN_GIVEN) && asks_for("Weapon_Sword_059", SPAWN_HAVE) && asks_for(NULL, 0));
    ach_look_afresh(), ach_rewards_afresh(), drain();

    // The last one counts the profile's: a new playthrough does not have its reward for that
    forget(file), ach_rewards_afresh(), no_items();
    FILE *f = fopen(file, "w");
    for (int i = 0; i < ach_count; i++) fprintf(f, "%s 1\n", ach_defs[i].id);
    fclose(f), ach_file_read(file);
    flag("IsGet.Obj_OneTouchBond", 1);
    ach_look(read_game, false, 6);
    CHECK(state("legend_of_kingdom").at && !ach_reached(find("legend_of_kingdom")) && asks_for(NULL, 0));
    drain();
}

static void list(void) {
    for (int i = 0; i < ach_count; i++) {
        const AchDef *d = &ach_defs[i];
        for (int k = 0; k < i; k++) CHECK(strcmp(d->id, ach_defs[k].id));
        CHECK(strlen(d->id) < 48 && !strpbrk(d->id, " \"\\") && d->icon && d->target > 0 && d->title && d->desc);
        CHECK((d->kind == ACH_FLAGS || d->kind == ACH_SUM || d->kind == ACH_REAL || d->kind == ACH_NUMBERED) == !!d->names);
        CHECK((d->kind == ACH_SET || d->kind == ACH_CHANGED) == !!d->hashes);
        if (d->kind == ACH_FLAGS) {   // the goal is the whole list
            int n = 0;
            while (d->names[n]) n++;
            CHECK(n == d->target);
        }
    }
}

static void chime(void) {
    static float l[4800], r[4800];
    ach_sound_mix(l, r, 4800, 48000, 1);
    for (int i = 0; i < 4800; i++) CHECK(!l[i] && !r[i]);
    ach_sound_play();
    float peak = 0, end = 1;
    for (int block = 0; block < 20; block++) {   // 2 s
        memset(l, 0, sizeof l);
        ach_sound_mix(l, r, 4800, 48000, 1);
        end = 0;
        for (int i = 0; i < 4800; i++) end = l[i] > end ? l[i] : end;
        peak = end > peak ? end : peak;
    }
    CHECK(peak > 0.1f && peak < 0.9f && end == 0);
}

// ---- what the engine asks of the rest of the port
int armor_icon(const char *actor, uint8_t *out, int pitch, int size) { (void)actor, (void)out, (void)pitch, (void)size; return 1; }
void rt_log(const char *fmt, ...) { (void)fmt; }
const char *cfg_get(const char *name) { (void)name; return NULL; }
int game_player_life_set(int quarters) { (void)quarters; return 0; }
const int rt_game_version = 143;

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    list();
    rules(argv[1]);
    counting(argv[1]);
    rewards(argv[1]);
    chime();
    puts(failed ? "achievements: FAILED" : "achievements: passed");
    return failed;
}
