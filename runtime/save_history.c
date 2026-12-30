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
                     "{\n  \"format\": 1,\n  \"id\": \"%s\",\n  \"created_utc\": \"%s\",\n"
                     "  \"game_version\": \"%s\",\n  \"hash\": \"%s\",\n  \"files\": %d,\n  \"size\": %llu\n}\n",
                     id, created, game_ver ? game_ver : "unknown", h->hex, h->files, (unsigned long long)h->bytes);
    char *path = tree_join(folder, "history.json");
    int ok = n > 0 && n < (int)sizeof text && plat_file_write(path, text, (size_t)n) && plat_file_flush(path);
    free(path);
    return ok;
}

// Adapted from machinewrapped, valentderah/totk-pc-recomp PR 2040, c6824b9f0 (MIT, see THIRD_PARTY_NOTICES.md).
static uint32_t cap_u32(const uint8_t *p) {
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}

static int parse_caption_file(const char *path, SaveCaption *out, uint8_t **jpeg_out, size_t *jpeg_len) {
    if (jpeg_out) *jpeg_out = NULL;
    if (jpeg_len) *jpeg_len = 0;
    if (out) memset(out, 0, sizeof *out);
    if (!out || plat_fs_kind(path) != PLAT_FS_FILE) return 0;
    int64_t fsize = plat_file_size(path);
    if (fsize < 0x1c0 || fsize > 256 * 1024) return 0;
    uint8_t *buf = malloc((size_t)fsize);
    if (!buf) return 0;
    PlatFile *f = plat_fs_open(path, 0, NULL);
    int64_t got = f ? plat_file_pread(f, buf, (size_t)fsize, 0) : -1;
    if (f) plat_file_close(f);
    if (got != fsize) { free(buf); return 0; }

    size_t len = (size_t)fsize;
    uint32_t data_off = cap_u32(buf + 8);
    if (data_off < 0x30 || data_off > len) { free(buf); return 0; }

    uint32_t loc_off = 0;
    int have_auto = 0;
    for (size_t off = 0x28; off + 8 <= data_off; off += 8) {
        uint32_t hash = cap_u32(buf + off), val = cap_u32(buf + off + 4);
        switch (hash) {
        case 0x25f03caa: out->is_auto_save = val != 0; have_auto = 1; break;
        case 0xc72044fc: out->is_cleared = val != 0; break;
        case 0x9811a3f7: out->year = (int32_t)val; break;
        case 0xdfd840d3: out->month = (int32_t)val; break;
        case 0xbd46f485: out->day = (int32_t)val; break;
        case 0x23f3d75e: out->hour = (int32_t)val; break;
        case 0x27853bf7: out->minute = (int32_t)val; break;
        case 0x5ee50bed: out->second = (int32_t)val; break;
        case 0xf74e0e8e: loc_off = val; break;
        }
    }
    if (!have_auto || out->year < 2002 || out->year > 2285 || out->month < 1 || out->month > 12 ||
        out->day < 1 || out->day > 31 || out->hour < 0 || out->hour >= 24 ||
        out->minute < 0 || out->minute >= 60 || out->second < 0 || out->second >= 60) {
        free(buf);
        return 0;
    }
    if (loc_off && loc_off < len) {
        size_t maxn = len - loc_off;
        if (maxn > sizeof out->location) maxn = sizeof out->location;
        size_t slen = strnlen((const char *)(buf + loc_off), maxn);
        if (slen < sizeof out->location) {
            memcpy(out->location, buf + loc_off, slen);
            out->location[slen] = 0;
        }
    }
    out->valid = 1;

    if (jpeg_out && jpeg_len) {
        size_t jstart = 0, jsize = 0;
        if (len > 0x478) {
            uint32_t declared = cap_u32(buf + 0x470);
            if (declared > 4 && declared <= len - 0x474u &&
                buf[0x474] == 0xff && buf[0x475] == 0xd8 && buf[0x476] == 0xff) {
                jstart = 0x474;
                jsize = declared;
            }
        }
        if (!jstart) {
            for (size_t i = data_off; i + 3 < len; i++) {
                if (buf[i] == 0xff && buf[i + 1] == 0xd8 && buf[i + 2] == 0xff) {
                    jstart = i;
                    break;
                }
            }
            if (jstart) {
                for (size_t i = len; i >= jstart + 2; i--) {
                    if (buf[i - 2] == 0xff && buf[i - 1] == 0xd9) {
                        jsize = i - jstart;
                        break;
                    }
                }
            }
        }
        if (jstart && jsize > 4 && jstart + jsize <= len) {
            uint8_t *copy = malloc(jsize);
            if (copy) {
                memcpy(copy, buf + jstart, jsize);
                *jpeg_out = copy;
                *jpeg_len = jsize;
            }
        }
    }
    free(buf);
    return 1;
}

static int record_slot(const char *newest_save_dir, const char *game_version, int slot) {
    if (!newest_save_dir || !*newest_save_dir) return 0;

    char slot_dir[1100], progress[1120];
    if (snprintf(slot_dir, sizeof slot_dir, "%s/slot_%02d", newest_save_dir, slot) >= (int)sizeof slot_dir) return 0;
    if (snprintf(progress, sizeof progress, "%s/progress.sav", slot_dir) >= (int)sizeof progress) return 0;
    if (plat_fs_kind(progress) != PLAT_FS_FILE) return 0;

    char caption[1120];
    SaveCaption info;
    snprintf(caption, sizeof caption, "%s/caption.sav", slot_dir);
    if (!parse_caption_file(caption, &info, NULL, NULL) || info.is_auto_save) return 0;
    TreeHash h;
    if (tree_hash(slot_dir, &h) || !h.files) return 0;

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
    TreeHash staged;
    int ok = !tree_copy(slot_dir, staging, &copy) && !tree_hash(staging, &staged) && !strcmp(h.hex, staged.hex) &&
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

int save_history_record(const char *root, const char *version) {
    if (!cfg_bool("TOTK_SAVE_MANUAL_HISTORY")) return 0;
    int count = 0;
    for (int i = 0; i < 6; i++) count += record_slot(root, version, i);
    return count;
}

int save_history_verified(const char *name, char *out, size_t cap) {
    SaveHistoryEntry e;
    TreeHash digest;
    if (!save_history_find(name, &e) || tree_hash_checkpoint(e.path, &digest) ||
        strcmp(e.hash, digest.hex)) return 0;
    return snprintf(out, cap, "%s", e.path) < (int)cap;
}

int fs_history_caption(const char *name, SaveCaption *out, uint8_t **jpeg, size_t *len) {
    SaveHistoryEntry e;
    char path[1100];
    if (!save_history_find(name, &e)) return 0;
    snprintf(path, sizeof path, "%s/caption.sav", e.path);
    return parse_caption_file(path, out, jpeg, len);
}

int fs_save_slot_digest(int slot, char hex[65]) {
    char dir[1100];
    TreeHash h;
    snprintf(dir, sizeof dir, "%s/slot_%02d", g_committed, slot);
    if (tree_hash(dir, &h)) return 0;
    memcpy(hex, h.hex, 65);
    return 1;
}

// Adapted from machinewrapped, valentderah/totk-pc-recomp PR 2040, c6824b9f0 (MIT, see THIRD_PARTY_NOTICES.md).
int64_t progress_play_seconds(const char *dir) {
    char path[1100];
    if (snprintf(path, sizeof path, "%s/progress.sav", dir) >= (int)sizeof path ||
        plat_fs_kind(path) != PLAT_FS_FILE) return -1;
    PlatFile *f = plat_fs_open(path, 0, NULL);
    if (!f) return -1;
    // Fast path: TotK 1.4.3 stores PlayTime (hash 0xe573f564, integer seconds) at offset 0x3b988.
    uint32_t kv[2];
    if (plat_file_pread(f, kv, sizeof kv, 0x3b988) == sizeof kv && kv[0] == 0xe573f564u) {
        plat_file_close(f);
        return (int64_t)kv[1];
    }
    // Fallback: scan the key-value header [0x28 .. data_off).
    uint32_t hdr[3];
    int64_t result = -1;
    if (plat_file_pread(f, hdr, sizeof hdr, 0) == sizeof hdr) {
        uint32_t data_off = hdr[2];
        if (data_off >= 0x30 && data_off <= 1024u * 1024u) {
            size_t span = (size_t)(data_off - 0x28u);
            uint8_t *buf = malloc(span);
            if (buf && plat_file_pread(f, buf, span, 0x28) == (int64_t)span) {
                for (size_t off = 0; off + 8 <= span; off += 8) {
                    uint32_t h, v;
                    memcpy(&h, buf + off, 4);
                    if (h == 0xe573f564u) {
                        memcpy(&v, buf + off + 4, 4);
                        result = (int64_t)v;
                        break;
                    }
                }
            }
            free(buf);
        }
    }
    plat_file_close(f);
    return result;
}

int64_t fs_save_slot_play_seconds(int slot) {
    char dir[1100];
    snprintf(dir, sizeof dir, "%s/slot_%02d", g_committed, slot);
    return progress_play_seconds(dir);
}
