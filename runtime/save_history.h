// Manual save history archive (<save_dir>-manual-history/) and optional native Load screen injection.
// Off by default (TOTK_SAVE_MANUAL_HISTORY=0, TOTK_SAVE_HISTORY_INJECT=0).
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "dirtree.h"

#define SAVE_HISTORY_MAX_ENTRIES 128

typedef struct {
    char id[80];           // folder name: YYYYMMDD-HHMMSS-mmm-<hash8>
    char created_utc[32];  // ISO-8601 UTC timestamp
    char hash[65];         // SHA-256 hex of manual slot contents
    char game_version[16]; // "1.2.1", "1.4.3", etc.
    char path[1024];       // absolute path to the archived checkpoint folder
    int has_caption;       // 1 if caption.sav is present
} SaveHistoryEntry;

// Computes "<committed_save_dir>-manual-history" into out. Returns 1 on success, 0 on overflow/invalid.
int save_history_dir(const char *committed_save_dir, char *out, size_t cap);

// Initializes the history archive path for the active save store (called once from save_live_open).
void save_history_init(const char *committed_save_dir, const char *game_version);

// Archives manual slots from newest_save_dir if TOTK_SAVE_MANUAL_HISTORY is enabled and its hash is unique.
// Runs on the background save commit thread. Returns 1 if a new checkpoint was archived, 0 otherwise.
int save_history_record(const char *newest_save_dir, const char *game_version);

// Lists archived manual checkpoints, newest first, into out[0..cap-1]. Returns total count written.
int save_history_list(SaveHistoryEntry *out, int cap);

// Finds one archived checkpoint by id. Returns 1 if found, 0 otherwise.
int save_history_find(const char *id, SaveHistoryEntry *out);

// Generation counter incremented whenever a new checkpoint is archived (for UI caching).
uint32_t save_history_generation(void);

typedef struct {
    int32_t year, month, day, hour, minute, second;
    uint8_t is_auto_save, is_cleared, valid;
    char location[64];
} SaveCaption;
int fs_history_caption(const char *name, SaveCaption *out, uint8_t **jpeg, size_t *len);
int fs_save_slot_digest(int slot, char hex[65]);
int64_t fs_save_slot_play_seconds(int slot);
int64_t progress_play_seconds(const char *dir);
int save_history_verified(const char *name, char *out, size_t cap);
