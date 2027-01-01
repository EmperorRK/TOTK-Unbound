// Shared by the platform layer's macOS files only (*_darwin.c); included first, so the system headers declare everything.
#pragma once
#include "plat_posix.h"

// A point in time of plat_now_ns in the ticks that the system's own waits count in, rounded up.
uint64_t plat_darwin_ticks(uint64_t ns);
// A number that the system keeps under a name (sysctl); none when there is no such.
uint64_t plat_darwin_number(const char *name, uint64_t none);
// For the fault handler: a write to addr faulted. 1: only the write watch had closed the page, and it is open now (plat_mem_darwin.c).
int plat_darwin_written(uint64_t addr);
