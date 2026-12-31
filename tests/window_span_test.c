// Test of runtime/window_span.c on made-up desks of monitors: sizes, places left of and above the main one, plugs pulled.
//   window_span_test [random <seed>]
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "window_span.h"

#define CHECK(c, ...) do { if (!(c)) { printf("line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); exit(1); } } while (0)

static SpanMonitor mon(int x, int y, int w, int h, uint64_t id) { return (SpanMonitor){{x, y, x + w, y + h}, id}; }

// What the setting covers must be x, y, w, h; w = 0: one monitor as ever
static void is(int line, const char *text, int whole, const SpanMonitor *m, int n, SpanMemory *memory, int x, int y, int w, int h) {
    SpanRect r = {0};
    const int several = window_span(text, whole, m, n, 16384, memory, &r);
    if (several != (w > 0) || (w && (r.left != x || r.top != y || r.right - r.left != w || r.bottom - r.top != h))) {
        printf("line %d: \"%s\" whole %d of %d: %d, %d,%d %dx%d\n", line, text, whole, n, several, r.left, r.top, r.right - r.left, r.bottom - r.top);
        exit(1);
    }
}
#define IS(...) is(__LINE__, __VA_ARGS__)

static void cases(void) {
    // three alike, the main one in the middle, listed in no order
    SpanMonitor three[] = {mon(0, 0, 1920, 1080, 1), mon(1920, 0, 1920, 1080, 2), mon(-1920, 0, 1920, 1080, 3)};
    window_span_sort(three, 3);
    CHECK(three[0].id == 3 && three[1].id == 1 && three[2].id == 2, "left to right");
    IS("one", 0, three, 3, NULL, 0, 0, 0, 0);
    IS("all", 0, three, 3, NULL, -1920, 0, 5760, 1080);
    IS("1,2", 0, three, 3, NULL, -1920, 0, 3840, 1080);
    IS(" 3 + 2", 0, three, 3, NULL, 0, 0, 3840, 1080);
    IS("1,3", 0, three, 3, NULL, -1920, 0, 5760, 1080);   // the one between is covered with them
    const char *const bad[] = {"", "2", "2,2", "1,4", "0,1", "1,-2", "left", "1,2x", "99999999999999999999,1"};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) IS(bad[i], 0, three, 3, NULL, 0, 0, 0, 0);
    IS("all", 0, three, 1, NULL, 0, 0, 0, 0);
    IS("all", 0, three, 0, NULL, 0, 0, 0, 0);

    // of different sizes, the smaller one lower down
    const SpanMonitor uneven[] = {mon(-2560, 400, 2560, 1440, 1), mon(0, 0, 3840, 2160, 2)};
    IS("all", 0, uneven, 2, NULL, -2560, 400, 6400, 1440);
    IS("all", 1, uneven, 2, NULL, -2560, 0, 6400, 2160);
    // one above the other
    const SpanMonitor above[] = {mon(0, 0, 2560, 1440, 1), mon(320, -1080, 1920, 1080, 2)};
    IS("all", 0, above, 2, NULL, 320, -1080, 1920, 2520);
    IS("all", 1, above, 2, NULL, 0, -1080, 2560, 2520);
    // four in a block share neither lines nor columns; two that meet at a corner do not either
    SpanMonitor four[] = {mon(1920, 1080, 1920, 1080, 4), mon(0, 1080, 1920, 1080, 2), mon(1920, 0, 1920, 1080, 3), mon(0, 0, 1920, 1080, 1)};
    window_span_sort(four, 4);
    for (int i = 0; i < 4; i++) CHECK(four[i].id == (uint64_t)i + 1, "top to bottom");
    IS("all", 0, four, 4, NULL, 0, 0, 3840, 2160);
    IS("1,4", 0, four, 4, NULL, 0, 0, 3840, 2160);
    // they share too few lines for a picture
    const SpanMonitor steps[] = {mon(0, 0, 1920, 1080, 1), mon(1920, 900, 1920, 1080, 2)};
    IS("all", 0, steps, 2, NULL, 0, 0, 3840, 1980);
    // more than the graphics card can show
    const SpanMonitor huge[] = {mon(0, 0, 7680, 4320, 1), mon(7680, 0, 7680, 4320, 2), mon(15360, 0, 7680, 4320, 3)};
    IS("all", 0, huge, 3, NULL, 0, 0, 0, 0);
    IS("1,2", 0, huge, 3, NULL, 0, 0, 15360, 4320);

    // plugs: 1 and 2 are chosen; the numbers move on, the monitors stay
    SpanMemory memory = {0};
    IS("1,2", 0, three, 3, &memory, -1920, 0, 3840, 1080);
    IS("1,2", 0, three + 1, 2, &memory, 0, 0, 0, 0);      // the left one is gone: not over the one nobody chose
    IS("1,2", 0, three, 2, &memory, -1920, 0, 3840, 1080);   // the right one is gone: it does not matter
    IS("1,2", 0, three, 3, &memory, -1920, 0, 3840, 1080);   // back again
    IS("2,3", 0, three, 3, &memory, 0, 0, 3840, 1080);       // another choice
    IS("all", 0, three + 1, 2, &memory, 0, 0, 3840, 1080);
    memory = (SpanMemory){0};
    IS("2,3", 0, three, 2, &memory, 0, 0, 0, 0);             // started without the third
    IS("2,3", 0, three, 3, &memory, 0, 0, 3840, 1080);       // which is plugged in later
}

static uint32_t seed;
static int rnd(int n) { seed = seed * 1664525u + 1013904223u; return (int)((seed >> 8) % (uint32_t)n); }

static void random_desk(void) {
    SpanMonitor m[6];
    const int n = 2 + rnd(5), column = rnd(2);
    int at = -rnd(9000);
    for (int i = 0; i < n; i++) {
        const int w = 800 + rnd(3000), h = 600 + rnd(1600), off = rnd(900) - 450;
        m[i] = column ? mon(off, at, w, h, (uint64_t)i + 1) : mon(at, off, w, h, (uint64_t)i + 1);
        at += column ? h : w;
    }
    window_span_sort(m, n);
    SpanRect all, shared;
    CHECK(window_span("all", 1, m, n, INT32_MAX, NULL, &all) && window_span("all", 0, m, n, INT32_MAX, NULL, &shared), "a desk of %d", n);
    CHECK(shared.left >= all.left && shared.top >= all.top && shared.right <= all.right && shared.bottom <= all.bottom, "the band is outside");
    CHECK(shared.right - shared.left >= 640 && shared.bottom - shared.top >= 360, "the band is too small");
    for (int i = 0; i < n; i++) {
        const SpanRect *r = &m[i].at;
        CHECK(r->left >= all.left && r->top >= all.top && r->right <= all.right && r->bottom <= all.bottom, "monitor %d is not covered", i + 1);
    }
}

int main(int argc, char **argv) {
    if (argc > 2) for (seed = (uint32_t)atoi(argv[2]) * 7919u, argc = 0; argc < 2000; argc++) random_desk();
    else cases();
    printf("ok\n");
    return 0;
}
