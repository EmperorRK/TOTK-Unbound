// Isolated save profiles (save_profile.h).
#include "save_profile.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "host.h"
#include "platform/platform.h"

static int is_windows_reserved(const char *name) {
    // Strip any extension after the first dot: Windows reserves "CON.txt" too.
    char stem[16];
    size_t len = 0;
    while (name[len] && name[len] != '.' && len < sizeof stem - 1) {
        stem[len] = (char)toupper((unsigned char)name[len]);
        len++;
    }
    stem[len] = 0;
    if (name[len] && name[len] != '.') return 0;   // longer than any reserved stem
    static const char *const kReserved[] = {
        "CON", "PRN", "AUX", "NUL",
        "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
        "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9",
    };
    for (size_t i = 0; i < sizeof kReserved / sizeof *kReserved; i++)
        if (!strcmp(stem, kReserved[i])) return 1;
    return 0;
}

int save_profile_is_default(const char *name) {
    return !name || !*name || !strcasecmp(name, SAVE_PROFILE_DEFAULT);
}

int save_profile_name_valid(const char *name) {
    if (!name || !*name) return 0;
    size_t len = strlen(name);
    if (len > SAVE_PROFILE_NAME_MAX) return 0;
    if (name[0] == ' ' || name[0] == '.' || name[len - 1] == ' ' || name[len - 1] == '.') return 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)name[i];
        int ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                 c == ' ' || c == '-' || c == '_' || c == '.' || c == '(' || c == ')';
        if (!ok) return 0;
    }
    if (save_profile_is_default(name)) return 0;
    if (is_windows_reserved(name)) return 0;
    return 1;
}

static void trim_line(char *s) {
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\r' || s[n - 1] == '\n' || s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = 0;
    size_t lead = 0;
    while (s[lead] == ' ' || s[lead] == '\t') lead++;
    if (lead) memmove(s, s + lead, n - lead + 1);
}

static int read_active_file(const char *base_dir, char *out, size_t cap) {
    char path[PLAT_PATH_MAX * 2];
    if (snprintf(path, sizeof path, "%s/save_profile.txt", base_dir) >= (int)sizeof path) return 0;
    uint64_t size = 0;
    uint8_t *raw = plat_file_read(path, &size);
    if (!raw) return 0;
    // Skip UTF-8 BOM if present
    size_t off = (size >= 3 && raw[0] == 0xEF && raw[1] == 0xBB && raw[2] == 0xBF) ? 3 : 0;
    size_t avail = size > off ? (size_t)(size - off) : 0;
    if (avail >= cap) avail = cap - 1;
    memcpy(out, raw + off, avail);
    out[avail] = 0;
    free(raw);
    // Keep only the first line
    char *nl = strpbrk(out, "\r\n");
    if (nl) *nl = 0;
    trim_line(out);
    return 1;
}

int save_profile_resolve(const char *base_dir, const char *override_name,
                         char *out, size_t cap,
                         char *active_out, size_t active_cap) {
    char chosen[64] = "";
    if (override_name && *override_name) {
        snprintf(chosen, sizeof chosen, "%s", override_name);
        trim_line(chosen);
    } else if (base_dir && *base_dir) {
        read_active_file(base_dir, chosen, sizeof chosen);
    }

    if (!save_profile_is_default(chosen)) {
        if (save_profile_name_valid(chosen)) {
            if (snprintf(out, cap, "%s/save-profiles/%s", base_dir, chosen) < (int)cap) {
                if (active_out && active_cap) snprintf(active_out, active_cap, "%s", chosen);
                return 1;
            }
        } else {
            rt_log("save_profile: ignoring invalid profile name '%s', falling back to Default", chosen);
        }
    }

    snprintf(out, cap, "%s/profile", base_dir);
    if (active_out && active_cap) snprintf(active_out, active_cap, "%s", SAVE_PROFILE_DEFAULT);
    return 0;
}
