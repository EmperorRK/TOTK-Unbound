// Shared by the platform layer's Linux files only (*_linux.c); included first, so the system headers declare everything.
#pragma once
#include "plat_posix.h"

// The bytes a thread's stack needs beside the room its function gets.
size_t plat_linux_stack_extra(void);
// The first number in a small file of /proc or /sys; 0 when there is none.
int plat_linux_read_number(const char *path, uint64_t *value);
