// Which monitors one borderless window covers (TOTK_BORDERLESS_MONITORS, TOTK_BORDERLESS_AREA). Only the geometry: it
// knows no window system, so tests/window_span_test.c can give it any desk of monitors.
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { SPAN_MONITORS = 16 };

typedef struct { int left, top, right, bottom; } SpanRect;   // screen pixels; left and top may be negative
typedef struct { SpanRect at; uint64_t id; } SpanMonitor;    // id: the same monitor has it again after a change

// The monitors a list of numbers stood for when all of them were there. Numbers go by place, so without this pulling a
// plug would hand the numbers on to monitors nobody chose.
typedef struct { char text[64]; int count; uint64_t id[SPAN_MONITORS]; } SpanMemory;

// Sorts by place: left to right, then top to bottom. A monitor's number in the setting is its place here, from 1.
void window_span_sort(SpanMonitor *m, int n);

// The rectangle for the setting's text ("one", "all" or numbers such as "1,2") on the sorted monitors m; memory may be
// NULL. whole: all of the chosen monitors, else only the band every one of them shows. 0: one monitor is to be covered
// as ever, because the setting says so, fewer than two of the chosen are there, or a side would pass max_side.
int window_span(const char *text, int whole, const SpanMonitor *m, int n, int max_side, SpanMemory *memory, SpanRect *out);

// From the window's back end, any thread: the monitors there are, sorted (0 where a window cannot cover several), and the
// longest side the graphics card can present.
int gfx_window_monitors(SpanMonitor *out, int max);
int gfx_window_max_side(void);
#ifdef __cplusplus
}
#endif
