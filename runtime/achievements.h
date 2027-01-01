// Achievements (achievements.c): goals of the game's own story and collections, off by default (TOTK_ACHIEVEMENTS).
//
// They are read from the game's saved state in memory and belong to the player's profile, not to one save: an unlocked one
// stays unlocked in every save, and the progress shown is the running game's. A thread of their own looks once a second.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "ui_text.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { ACH_STORY, ACH_LIGHT, ACH_EXPLORE, ACH_COMBAT, ACH_COLLECT, ACH_GROUPS } AchGroup;

typedef enum {
    ACH_FLAGS,      // how many of `names` are on
    ACH_SUM,        // the sum of the whole numbers `names`
    ACH_REAL,       // the number names[0]
    ACH_NUMBERED,   // how many of the enums names[0] (a format), 0 to count - 1, are at `value`
    ACH_SET,        // how many of the flags `hashes` are on
    ACH_CHANGED,    // how many of the enums `hashes` are not at `value`
    ACH_KOROKS,     // Korok seeds
    ACH_ALL,        // every other one that is not `extra`
} AchKind;

typedef struct {
    const char *id;             // in achievements.txt and for RecompLauncher: never changed, never used again
    UiTextId title, desc;
    const char *icon;           // the game's picture of this actor
    AchGroup group;
    AchKind kind;
    int target, unit;           // unit: what one step of ACH_SUM and ACH_REAL is worth, 0 as 1
    const char *const *names;   // up to a NULL
    const uint32_t *hashes;
    int count;                  // of hashes, or of ACH_NUMBERED
    uint32_t value;             // an enum's value: the hash of its name
    bool extra;                 // not needed for ACH_ALL
} AchDef;
extern const AchDef ach_defs[];
extern const int ach_count;     // at most ACH_MOST
enum { ACH_MOST = 64 };

// ---- for the menu and the pop-up; any thread
typedef struct {
    int64_t at;        // when it was unlocked (Unix time), 0 not yet
    int progress;      // in the running game
    bool held;         // reached with a cheat on, so not unlocked
    bool found;        // unlocked because a loaded save had it already
} AchState;
void ach_state(int i, AchState *out);
int ach_unlocked(void);
int ach_target(int i);
bool ach_paused(void);        // a cheat is on, or was a moment ago
bool ach_cheated(void);       // one was on in this run, with achievements on
void ach_reset(void);         // locks them all; what the running game has comes back at the next look

typedef enum { ACH_NOTE_UNLOCKED, ACH_NOTE_FOUND, ACH_NOTE_REPORTED, ACH_NOTE_REWARD, ACH_NOTE_REWARDS, ACH_NOTE_CHEST } AchNoteKind;
typedef struct {
    AchNoteKind kind;
    int n;                    // UNLOCKED, REWARD, CHEST: which; FOUND: how many; REWARDS: how many items
    unsigned items;           // REWARD, CHEST: which of its items, a bit each
    uint8_t *icon;            // ACH_ICON square RGBA, or NULL; whoever takes the note frees it
} AchNote;
enum { ACH_ICON = 128 };
bool ach_note_push(AchNoteKind kind, int n);   // false: the queue is full
bool ach_note_push_items(AchNoteKind kind, int n, unsigned items);
bool ach_note_take(AchNote *out);

enum { ACH_ITEMS = 3 };
const char *const *ach_reward(int i);   // the actors of its reward, up to a NULL (achievements_rewards.c)

void ach_frame(void);         // every present: starts the thread once the setting is on

// ---- the parts below it
// The game's saved values (achievements_live.c). type: B a flag, I a whole number, F a number, E an enum's value. false when
// it cannot be read.
bool ach_live_ready(void);
bool ach_live_read(char type, uint32_t hash, uint32_t *bits);

// One look at the game; the thread's work without the clock and the files, for tests/achievements_test.c.
typedef bool (*AchRead)(char type, uint32_t hash, uint32_t *bits);
int ach_progress(const AchDef *d, AchRead read);
bool ach_look(AchRead read, bool cheating, int64_t now);   // true when something is to be saved
void ach_look_afresh(void);                                // another save was loaded: what it has already is not news
bool ach_reached(int i);                                   // unlocked, and the running game has reached it too
void ach_rewards_look(AchRead read);                       // after a look: gives what is due, one item at a time
void ach_rewards_afresh(void);                             // another save was loaded
bool ach_file_read(const char *path);
bool ach_file_write(const char *path);

void ach_sound_play(void);    // achievements_sound.c: the chime
void ach_sound_mix(float *left, float *right, int n, int rate, float gain);   // the sound thread; adds it to its two rows

#ifdef __cplusplus
}
#endif
