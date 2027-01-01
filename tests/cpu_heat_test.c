// Which thermal zones the overlay's CPU temperature believes (runtime/platform/plat_load_win.c), with made-up zones behind
// a pretended pdh.dll: clang -std=gnu11 -Iruntime tests/cpu_heat_test.c -o <out> && <out>. Windows only; opens no game.
#include "../runtime/platform/plat_load_win.c"

#include <math.h>

typedef struct { const wchar_t *name; double kelvin; } Reading;
static Reading now[40];
static int count, collect_fails, fails, checks;

static PDH_STATUS WINAPI fake_open(const wchar_t *source, DWORD_PTR user, PDH_HQUERY *q) { (void)source, (void)user; *q = (PDH_HQUERY)1; return 0; }
static PDH_STATUS WINAPI fake_add(PDH_HQUERY q, const wchar_t *path, DWORD_PTR user, PDH_HCOUNTER *c) {
    (void)q, (void)user;
    if (!wcsstr(path, L"Thermal Zone")) return PDH_CSTATUS_NO_OBJECT;
    *c = (PDH_HCOUNTER)1;
    return 0;
}
static PDH_STATUS WINAPI fake_collect(PDH_HQUERY q) { (void)q; return collect_fails ? PDH_NO_DATA : 0; }
static PDH_STATUS WINAPI fake_values(PDH_HCOUNTER c, DWORD form, DWORD *size, DWORD *n, PDH_FMT_COUNTERVALUE_ITEM_W *v) {
    (void)c, (void)form;
    if (!count) return PDH_CSTATUS_NO_INSTANCE;
    DWORD need = (DWORD)(count * sizeof *v);
    if (!v || *size < need) return *size = need, PDH_MORE_DATA;
    for (int i = 0; i < count; i++) {
        v[i].szName = (wchar_t *)now[i].name;
        v[i].FmtValue.CStatus = PDH_CSTATUS_VALID_DATA;
        v[i].FmtValue.doubleValue = now[i].kelvin;
    }
    *n = (DWORD)count;
    return 0;
}
static PDH_STATUS WINAPI fake_close(PDH_HQUERY q) { (void)q; return 0; }

void *plat_lib_open(const char *name) { (void)name; return &now; }
void *plat_lib_sym(void *lib, const char *name) {
    (void)lib;
    return !strcmp(name, "PdhOpenQueryW") ? (void *)fake_open : !strcmp(name, "PdhAddEnglishCounterW") ? (void *)fake_add :
           !strcmp(name, "PdhCollectQueryData") ? (void *)fake_collect : !strcmp(name, "PdhCloseQuery") ? (void *)fake_close : (void *)fake_values;
}
void plat_once(PlatOnce *o, void (*fn)(void *), void *arg) { (void)o; fn(arg); }
uint64_t plat_process_cpu_ns(void) { return 0; }

static float heat(PlatLoad *l, int n, const Reading *r) {
    float total, own, c;
    memcpy(now, r, (size_t)n * sizeof *r);
    count = n;
    plat_cpu_load(l, &total, &own, &c);
    return c;
}
#define HEAT(l, ...) heat(l, sizeof((Reading[]){__VA_ARGS__}) / sizeof(Reading), (Reading[]){__VA_ARGS__})
static void expect(const char *what, float got, double kelvin) {   // 0 K: no temperature
    float want = kelvin > 0 ? (float)(kelvin - 273.15) : -1;
    checks++;
    if (fabsf(got - want) > 0.01f) fails++, printf("FAIL %s: %.2f, not %.2f\n", what, got, want);
}

#define FIXED L"\\_TZ.TZ00"
#define CPU L"\\_TZ.TZ01"
#define BOARD L"\\_TZ.TZ02"

int main(void) {
    PlatLoad *l = plat_load_open(NULL, -1);
    expect("nothing has moved yet", HEAT(l, {FIXED, 348}, {CPU, 320}, {BOARD, 305}), 0);
    expect("a fixed 75 is left out", HEAT(l, {FIXED, 348}, {CPU, 331}, {BOARD, 305}), 331);
    expect("the hottest that moved", HEAT(l, {FIXED, 348}, {CPU, 340}, {BOARD, 306}), 340);
    expect("above the fixed one", HEAT(l, {FIXED, 348}, {CPU, 361}, {BOARD, 306}), 361);
    expect("back at its first value it still counts", HEAT(l, {FIXED, 348}, {CPU, 320}, {BOARD, 306}), 320);
    expect("another order", HEAT(l, {BOARD, 306}, {CPU, 333}, {FIXED, 348}), 333);
    expect("a zone went away", HEAT(l, {FIXED, 348}, {BOARD, 306}), 306);
    collect_fails = 1;
    expect("no reading", HEAT(l, {CPU, 333}), 0);
    collect_fails = 0;
    expect("no zones any more", heat(l, 0, now), 0);
    plat_load_close(l);

    l = plat_load_open(NULL, -1);
    for (int i = 0; i < 50; i++) expect("all fixed", HEAT(l, {FIXED, 348}, {CPU, 301}), 0);
    plat_load_close(l);

    l = plat_load_open(NULL, -1);
    expect("nonsense", HEAT(l, {FIXED, 0}, {CPU, 273.15}, {BOARD, 6553.5}), 0);
    expect("other nonsense", HEAT(l, {FIXED, -40}, {CPU, NAN}, {BOARD, 500}), 0);
    expect("nonsense, then a fixed value", HEAT(l, {FIXED, 348}, {CPU, 320}, {BOARD, 0}), 0);
    expect("nonsense in between is no change", HEAT(l, {FIXED, 0}, {CPU, 0}, {BOARD, 0}), 0);
    expect("the fixed value again", HEAT(l, {FIXED, 348}, {CPU, 325}, {BOARD, 6553.5}), 325);
    plat_load_close(l);

    l = plat_load_open(NULL, -1);
    for (int i = 0; i < 3; i++) expect("no zones", heat(l, 0, now), 0);
    plat_load_close(l);

    static wchar_t names[40][8];   // more zones than there is room for
    Reading many[40];
    l = plat_load_open(NULL, -1);
    for (int turn = 0; turn < 2; turn++) {
        for (int i = 0; i < 40; i++) swprintf(names[i], 8, L"z%d", i), many[i] = (Reading){names[i], 300 + i + turn};
        expect("many zones", heat(l, 40, many), turn ? 332 : 0);
    }
    plat_load_close(l);
    printf("%d of %d checks failed\n", fails, checks);
    return fails != 0;
}
