#include <stdlib.h>
#include <string.h>

#include "window_span.h"

static int by_place(const void *a, const void *b) {
    const SpanRect *x = &((const SpanMonitor *)a)->at, *y = &((const SpanMonitor *)b)->at;
    if (x->left != y->left) return x->left < y->left ? -1 : 1;
    return (x->top > y->top) - (x->top < y->top);
}

void window_span_sort(SpanMonitor *m, int n) { qsort(m, (size_t)n, sizeof *m, by_place); }

// Marks the monitors the numbers in text name. 0 when one of them is not there or the text is something else.
static int by_number(const char *text, int n, char *picked) {
    int named = 0;
    memset(picked, 0, SPAN_MONITORS);
    while (*text) {
        char *end;
        if (*text < '0' || *text > '9') { if (!strchr(" ,+", *text)) return 0; text++; continue; }
        const long number = strtol(text, &end, 10);
        if (number < 1 || number > n) return 0;
        picked[number - 1] = 1, named = 1, text = end;
    }
    return named;
}

static void remember(SpanMemory *memory, const char *text, const SpanMonitor *m, int n, const char *picked) {
    strncpy(memory->text, text, sizeof memory->text - 1);
    memory->count = 0;
    for (int i = 0; i < n; i++) if (picked[i]) memory->id[memory->count++] = m[i].id;
}

static void pick(const char *text, const SpanMonitor *m, int n, SpanMemory *memory, char *picked) {
    if (memory && memory->count && !strncmp(memory->text, text, sizeof memory->text - 1)) {
        memset(picked, 0, SPAN_MONITORS);
        for (int i = 0; i < n; i++)
            for (int k = 0; k < memory->count; k++) picked[i] |= m[i].id == memory->id[k];
        return;
    }
    if (memory) memory->count = 0;
    if (!by_number(text, n, picked)) memset(picked, 0, SPAN_MONITORS);
    else if (memory) remember(memory, text, m, n, picked);
}

static int max_of(int a, int b) { return a > b ? a : b; }
static int min_of(int a, int b) { return a < b ? a : b; }

enum { LEAST_W = 640, LEAST_H = 360 };   // a band smaller than the smallest window is no picture

int window_span(const char *text, int whole, const SpanMonitor *m, int n, int max_side, SpanMemory *memory, SpanRect *out) {
    char picked[SPAN_MONITORS];
    int count = 0;
    SpanRect all = {0}, common = {0};
    if (n > SPAN_MONITORS) n = SPAN_MONITORS;
    if (!strcmp(text, "one")) return 0;
    if (!strcmp(text, "all")) memset(picked, 1, sizeof picked);
    else pick(text, m, n, memory, picked);
    for (int i = 0; i < n; i++) {
        const SpanRect *r = &m[i].at;
        if (!picked[i]) continue;
        if (!count++) { all = common = *r; continue; }
        all = (SpanRect){min_of(all.left, r->left), min_of(all.top, r->top), max_of(all.right, r->right), max_of(all.bottom, r->bottom)};
        common = (SpanRect){max_of(common.left, r->left), max_of(common.top, r->top), min_of(common.right, r->right), min_of(common.bottom, r->bottom)};
    }
    if (count < 2) return 0;
    *out = all;
    // Side by side they share lines, one above the other columns. In a block of four neither: then it is all of it
    if (!whole && common.bottom - common.top >= LEAST_H) out->top = common.top, out->bottom = common.bottom;
    else if (!whole && common.right - common.left >= LEAST_W) out->left = common.left, out->right = common.right;
    return out->right - out->left <= max_side && out->bottom - out->top <= max_side;
}
