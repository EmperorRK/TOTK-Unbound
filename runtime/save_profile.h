// Isolated save profiles: Default keeps <install>/profile untouched, named profiles live in
// <install>/save-profiles/<name>/, and <install>/save_profile.txt stores the active profile name.
// Each profile is a complete isolated profile folder (save slots, album, compendium, Hero's Path, options).
#pragma once
#include <stddef.h>

#define SAVE_PROFILE_DEFAULT "Default"
#define SAVE_PROFILE_NAME_MAX 32

// 1 if name is a valid non-Default profile name (1..32 ASCII letters, digits, spaces, - _ . ( ),
// not starting/ending with space or dot, not "Default", not a Windows reserved device name).
int save_profile_name_valid(const char *name);

// 1 if name is NULL, empty, or "Default" (case-insensitive).
int save_profile_is_default(const char *name);

// Reads <base_dir>/save_profile.txt (or uses override_name if non-empty) and writes the resolved
// profile directory into out (and active profile name into active_out, if non-NULL).
// Returns 1 if a named profile was resolved, 0 if Default (<base_dir>/profile) was selected.
int save_profile_resolve(const char *base_dir, const char *override_name,
                         char *out, size_t cap,
                         char *active_out, size_t active_cap);
