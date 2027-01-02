// What the stress tests of the platform layer (platform_*_test.c) share: the checks, and the watchdog that ends a test which
// stops making progress.
#pragma once
#include <stdio.h>

#include "platform.h"

static double secs = 1.0;
static const char *now_running = "start";
static volatile int64_t progress;
static volatile int32_t failures, stop;

#define CHECK(ok, ...) do { \
    if (!(ok) && plat_inc32(&failures) <= 20) { printf("FAIL %s: ", now_running); printf(__VA_ARGS__); puts(""); fflush(stdout); } \
} while (0)

static void watchdog(void *arg) {
    (void)arg;
    int64_t seen = -1;
    for (int still = 0;;) {
        plat_sleep_ms(500);
        int64_t p = plat_add64(&progress, 0);
        still = p == seen ? still + 1 : 0;
        seen = p;
        if (still >= 10) {
            printf("HANG %s: no progress for 5 s\n", now_running);
            fflush(stdout);
            plat_exit(3);
        }
    }
}
