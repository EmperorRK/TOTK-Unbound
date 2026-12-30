// Manual save history archive and native Load screen injection (save_history.h).
#include "save_history.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cfg.h"
#include "host.h"
#include "platform/platform.h"

enum { WAIT_MS = 2000 };

static PlatMutex g_lock = PLAT_MUTEX_INIT;
static char g_committed[1024];
static char g_hist_dir[1024];
static char g_game_ver[16];
static uint32_t g_gen;

// Keep the same checkpoint from the title preview through the last load read.
static struct {
    int ready;
    char path[2][1024];
} injected;

int save_history_dir(const char *committed_save_dir, char *out, size_t cap) {
    if (!committed_save_dir || !*committed_save_dir || !out || !cap) return 0;
    size_t n = strlen(committed_save_dir);
    while (n > 1 && (committed_save_dir[n - 1] == '/' || committed_save_dir[n - 1] == '\\')) n--;
    int w = snprintf(out, cap, "%.*s-manual-history", (int)n, committed_save_dir);
    return w > 0 && (size_t)w < cap;
}

void save_history_init(const char *committed_save_dir, const char *game_version) {
    plat_mutex_lock(&g_lock);
    snprintf(g_committed, sizeof g_committed, "%s", committed_save_dir ? committed_save_dir : "");
    if (!save_history_dir(g_committed, g_hist_dir, sizeof g_hist_dir)) g_hist_dir[0] = 0;
    snprintf(g_game_ver, sizeof g_game_ver, "%s", game_version ? game_version : "unknown");
    memset(&injected, 0, sizeof injected);
    __atomic_fetch_add(&g_gen, 1, __ATOMIC_RELEASE);
    plat_mutex_unlock(&g_lock);
}

uint32_t save_history_generation(void) {
    return __atomic_load_n(&g_gen, __ATOMIC_ACQUIRE);
}

// ---- metadata parsing/writing (history.json)
static void json_str(const char *text, const char *key, char *out, size_t cap) {
    *out = 0;
    if (!text) return;
    size_t klen = strlen(key);
    for (const char *s = text; (s = strchr(s, '"')); s++) {
        if (strncmp(s + 1, key, klen) || s[1 + klen] != '"') continue;
        s += klen + 2;
        s += strspn(s, " \t\r\n");
        if (*s != ':') continue;
        s++;
        s += strspn(s, " \t\r\n");
        if (*s == '"') s++;
        size_t len = strcspn(s, "\"\\,\r\n}");
        if (len >= cap) len = cap - 1;
        memcpy(out, s, len);
        out[len] = 0;
        return;
    }
}

static int is_entry_name(const char *name) {
    // YYYYMMDD-HHMMSS-mmm-<8 hex>
    if (!name || name[0] == '.' || strlen(name) != 28 || strspn(name + 20, "0123456789abcdefABCDEF") != 8) return 0;
    if (name[8] != '-' || name[15] != '-' || name[19] != '-') return 0;
    for (int i = 0; i < 8; i++) if (name[i] < '0' || name[i] > '9') return 0;
    for (int i = 9; i < 15; i++) if (name[i] < '0' || name[i] > '9') return 0;
    for (int i = 16; i < 19; i++) if (name[i] < '0' || name[i] > '9') return 0;
    return 1;
}

static int read_entry(const char *hist_dir, const char *name, SaveHistoryEntry *out) {
    memset(out, 0, sizeof *out);
    if (!is_entry_name(name)) return 0;
    if (snprintf(out->path, sizeof out->path, "%s/%s", hist_dir, name) >= (int)sizeof out->path) return 0;
    char prog[1100], cap_path[1100], meta_path[1100];
    snprintf(prog, sizeof prog, "%s/progress.sav", out->path);
    if (plat_fs_kind(prog) != PLAT_FS_FILE) return 0;
    snprintf(out->id, sizeof out->id, "%s", name);
    snprintf(cap_path, sizeof cap_path, "%s/caption.sav", out->path);
    out->has_caption = plat_fs_kind(cap_path) == PLAT_FS_FILE;
    snprintf(meta_path, sizeof meta_path, "%s/history.json", out->path);
    uint64_t sz = 0;
    char *raw = (char *)plat_file_read(meta_path, &sz);
    if (raw && sz <= 16384) {
        json_str(raw, "created_utc", out->created_utc, sizeof out->created_utc);
        json_str(raw, "hash", out->hash, sizeof out->hash);
        json_str(raw, "game_version", out->game_version, sizeof out->game_version);
    }
    free(raw);
    if (!out->created_utc[0]) {
        snprintf(out->created_utc, sizeof out->created_utc, "%.4s-%.2s-%.2sT%.2s:%.2s:%.2sZ",
                 name, name + 4, name + 6, name + 9, name + 11, name + 13);
    }
    return 1;
}

static int by_newest(const void *a, const void *b) {
    return strcmp(((const SaveHistoryEntry *)b)->id, ((const SaveHistoryEntry *)a)->id);
}

static int list_locked(SaveHistoryEntry *out, int cap) {
    if (!g_hist_dir[0] || plat_fs_kind(g_hist_dir) != PLAT_FS_DIR) return 0;
    TreeList l;
    if (tree_list(g_hist_dir, &l)) return 0;
    SaveHistoryEntry *all = calloc((size_t)(l.count > 0 ? l.count : 1), sizeof *all);
    int n = 0;
    if (all) {
        for (int i = 0; i < l.count; i++) {
            if (l.entry[i].kind != PLAT_FS_DIR) continue;
            if (read_entry(g_hist_dir, l.entry[i].name, &all[n])) n++;
        }
        if (n > 1) qsort(all, (size_t)n, sizeof *all, by_newest);
        int take = n < cap ? n : cap;
        if (out && take > 0) memcpy(out, all, (size_t)take * sizeof *out);
        free(all);
        tree_list_free(&l);
        return take;
    }
    tree_list_free(&l);
    return 0;
}

int save_history_list(SaveHistoryEntry *out, int cap) {
    plat_mutex_lock(&g_lock);
    int n = list_locked(out, cap);
    plat_mutex_unlock(&g_lock);
    return n;
}

int save_history_find(const char *id, SaveHistoryEntry *out) {
    if (!id || !out || !is_entry_name(id)) return 0;
    plat_mutex_lock(&g_lock);
    int ok = g_hist_dir[0] && read_entry(g_hist_dir, id, out);
    plat_mutex_unlock(&g_lock);
    return ok;
}

static int hash_exists_locked(const char *hex) {
    if (!g_hist_dir[0] || plat_fs_kind(g_hist_dir) != PLAT_FS_DIR) return 0;
    TreeList l;
    if (tree_list(g_hist_dir, &l)) return 0;
    int found = 0;
    for (int i = 0; i < l.count && !found; i++) {
        if (l.entry[i].kind != PLAT_FS_DIR) continue;
        if (!is_entry_name(l.entry[i].name) || strncmp(l.entry[i].name + 20, hex, 8)) continue;
        SaveHistoryEntry e;
        if (read_entry(g_hist_dir, l.entry[i].name, &e) && e.hash[0] && !strcmp(e.hash, hex)) found = 1;
    }
    tree_list_free(&l);
    return found;
}

static int write_history_json(const char *folder, const char *id, const char *created, const char *game_ver, const TreeHash *h) {
    char text[512];
    int n = snprintf(text, sizeof text,
                     "{\n  \"format\": 1,\n  \"id\": \"%s\",\n  \"created_utc\": \"%s\",\n  \"slot\": \"slot_00\",\n"
                     "  \"game_version\": \"%s\",\n  \"hash\": \"%s\",\n  \"files\": %d,\n  \"size\": %llu\n}\n",
                     id, created, game_ver ? game_ver : "unknown", h->hex, h->files, (unsigned long long)h->bytes);
    char *path = tree_join(folder, "history.json");
    int ok = n > 0 && n < (int)sizeof text && plat_file_write(path, text, (size_t)n) && plat_file_flush(path);
    free(path);
    return ok;
}

int save_history_record(const char *newest_save_dir, const char *game_version) {
    if (!cfg_bool("TOTK_SAVE_MANUAL_HISTORY")) return 0;
    if (!newest_save_dir || !*newest_save_dir) return 0;

    char slot0[1100], prog0[1120];
    if (snprintf(slot0, sizeof slot0, "%s/slot_00", newest_save_dir) >= (int)sizeof slot0) return 0;
    if (snprintf(prog0, sizeof prog0, "%s/progress.sav", slot0) >= (int)sizeof prog0) return 0;
    if (plat_fs_kind(prog0) != PLAT_FS_FILE) return 0;

    TreeHash h;
    if (tree_hash(slot0, &h) || !h.files) return 0;

    plat_mutex_lock(&g_lock);
    if (!g_hist_dir[0]) {
        plat_mutex_unlock(&g_lock);
        return 0;
    }
    if (hash_exists_locked(h.hex)) {
        plat_mutex_unlock(&g_lock);
        return 0;
    }
    if (tree_make(g_hist_dir)) {
        plat_mutex_unlock(&g_lock);
        rt_log("save_history: cannot create %s", g_hist_dir);
        return 0;
    }

    uint64_t ms = plat_unix_time_ns() / 1000000u;
    struct tm t;
    plat_gmtime((int64_t)(ms / 1000u), &t);
    int year = t.tm_year + 1900, month = t.tm_mon + 1, thousandth = (int)(ms % 1000u);
    char created[32], id[80];
    snprintf(created, sizeof created, "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ",
             year % 10000, month, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec, thousandth);
    snprintf(id, sizeof id, "%04d%02d%02d-%02d%02d%02d-%03d-%.8s",
             year % 10000, month, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec, thousandth, h.hex);

    char *staging = tree_join(g_hist_dir, ".staging");
    char *dest = tree_join(g_hist_dir, id);
    tree_delete(staging, WAIT_MS, NULL);
    TreeCopy copy = {.durable = 1};
    int ok = !tree_copy(slot0, staging, &copy) &&
             write_history_json(staging, id, created, game_version ? game_version : g_game_ver, &h) &&
             !tree_move(staging, dest, WAIT_MS);
    if (!ok) {
        tree_delete(staging, 0, NULL);
        rt_log("save_history: failed to archive manual save %s", id);
    } else {
        __atomic_fetch_add(&g_gen, 1, __ATOMIC_RELEASE);
        rt_log("save_history: archived manual save %s (%d files, %.1f KiB)", id, h.files, h.bytes / 1024.0);
    }
    free(staging);
    free(dest);
    plat_mutex_unlock(&g_lock);
    return ok;
}

static void inject_locked(void) {
    char slot[1100];
    TreeHash active;
    snprintf(slot, sizeof slot, "%s/slot_00", g_committed);
    int current = !tree_hash(slot, &active) && active.files;
    SaveHistoryEntry entries[3];
    int count = list_locked(entries, 3), row = 0;
    for (int i = 0; i < count && row < 2; i++) {
        if (current && !strcmp(active.hex, entries[i].hash)) continue;
        snprintf(injected.path[row++], sizeof injected.path[0], "%s", entries[i].path);
    }
    injected.ready = 1;
}

static int archive_row(const char *name) {
    if (!strncmp(name, "slot_05/", 8)) return 0;
    if (!strncmp(name, "slot_04/", 8)) return 1;
    return -1;
}

int save_history_read_path(const char *relative, char *out, size_t cap) {
    int row = archive_row(relative);
    if (row < 0 || !cfg_bool("TOTK_SAVE_HISTORY_INJECT")) return 0;
    const char *leaf = relative + 8;
    if (!*leaf || strpbrk(leaf, "/\\:") || *leaf == '.' || !strcmp(leaf, "history.json")) return 0;
    plat_mutex_lock(&g_lock);
    if (!injected.ready) inject_locked();
    int mapped = injected.path[row][0] != 0;
    if (mapped && snprintf(out, cap, "%s/%s", injected.path[row], leaf) >= (int)cap) out[0] = 0;
    plat_mutex_unlock(&g_lock);
    return mapped;
}

void save_history_written(const char *relative) {
    int row = archive_row(relative);
    if (row < 0 || !cfg_bool("TOTK_SAVE_HISTORY_INJECT")) return;
    plat_mutex_lock(&g_lock);
    if (!injected.ready) inject_locked();
    injected.path[row][0] = 0;
    plat_mutex_unlock(&g_lock);
}
