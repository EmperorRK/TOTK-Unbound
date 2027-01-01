// Shared by the platform layer's files for Linux and macOS (*_posix.c, *_linux.c, *_darwin.c); included first, so the system
// headers declare everything.
#pragma once
#ifdef __linux__
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#endif
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#include "platform.h"

// A signal stack for the calling thread, so faults are still handled when its own stack is used up (plat_signal_stack.h).
void plat_signal_stack(void);
// Starts a program (a path, or a name to look for) in a session of its own, with no descriptor of ours; folder may be NULL.
// 1 when it runs. Nobody has to wait for it (plat_process_posix.c).
int plat_start_apart(const char *program, char *const *argv, const char *folder);
