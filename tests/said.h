// For tests of one renderer file: what the port logs is kept in said, a failed CHECK prints it and ends the test with 1,
// and rnd gives the same numbers for the same seed.
#pragma once
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(c, ...) ((c) ? (void)0 : wrong(__LINE__, __VA_ARGS__))
static char said[1 << 16];
static size_t said_n;
static uint32_t seed = 1;
static _Noreturn void wrong(int line, const char *f, ...) {
    va_list a;
    va_start(a, f);
    printf("line %d: ", line), vprintf(f, a), printf("\n%s", said);
    va_end(a);
    exit(1);
}
static uint32_t rnd(uint32_t n) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) % n; }
void rt_log(const char *f, ...) {
    va_list a;
    va_start(a, f);
    if (said_n > sizeof said - 4096) said_n = 0;
    said_n += (size_t)vsnprintf(said + said_n, 2048, f, a);
    va_end(a);
    said[said_n++] = '\n', said[said_n] = 0;
}
