// What runtime/launcher_report.c tells RecompLauncher, read at the other end of a real pipe (Windows) or socket (Linux):
// nothing before the notice was seen, each thing once, all of it again to a launcher that comes back, nothing once it is off.
#ifndef _WIN32
#define _GNU_SOURCE
#endif
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "achievements.h"
#include "cfg.h"
#include "fs.h"
#include "gfx.h"
#include "host.h"
#include "launcher_report.h"
#include "modules.h"
#include "platform/platform.h"

static int failed;
#define CHECK(x) do { if (!(x)) printf("line %d: %s\n", __LINE__, #x), failed = 1; } while (0)

// ---- the port around it
static _Atomic int on = 1, cheated, loads, notice, unlocked[ACH_MOST];
int cfg_bool(const char *name) { (void)name; return on; }
bool ach_cheated(void) { return cheated; }
bool ach_note_push(AchNoteKind kind, int n) { (void)n; if (kind == ACH_NOTE_REPORTED) notice++; return true; }
void ach_state(int i, AchState *s) { *s = (AchState){.at = unlocked[i] ? 100 : 0, .found = unlocked[i] == 2}; }
uint32_t fs_save_load_count(void) { return (uint32_t)loads; }
uint64_t gfx_presents_shown(void) { return 77; }
const char rt_port_label[] = "9.9.9";
void rt_log(const char *fmt, ...) { (void)fmt; }

// ---- the launcher
static char heard[4096];
#ifdef _WIN32
#include <windows.h>
static char name[] = "\\\\.\\pipe\\totk-launcher-report-check-0000000000";
static HANDLE server;
static void serve(void) {
    server = CreateNamedPipeA(name, PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_NOWAIT, 1, 4096, 4096, 0, NULL);
    CHECK(server != INVALID_HANDLE_VALUE);
}
static void hang_up(void) { CloseHandle(server); }
static bool visited(void) { return ConnectNamedPipe(server, NULL) || GetLastError() == ERROR_PIPE_CONNECTED || GetLastError() == ERROR_NO_DATA; }
static void hear(void) {
    DWORD n = 0;
    const size_t have = strlen(heard);
    if (ReadFile(server, heard + have, (DWORD)(sizeof heard - 1 - have), &n, NULL)) heard[have + n] = 0;
}
static void set_session(void) {
    snprintf(name, sizeof name, "\\\\.\\pipe\\totk-launcher-report-check-%lu", GetCurrentProcessId());
    _putenv_s("RL_SESSION", name);
}
#else
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
static char name[100];
static int server = -1, peer = -1;
static void serve(void) {
    struct sockaddr_un at = {.sun_family = AF_UNIX};
    snprintf(at.sun_path, sizeof at.sun_path, "%s", name);
    unlink(name);
    server = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0);
    CHECK(!bind(server, (struct sockaddr *)&at, sizeof at) && !listen(server, 1));
}
static void hang_up(void) { close(peer), close(server), peer = -1; unlink(name); }
static bool visited(void) { return peer >= 0 || (peer = accept4(server, NULL, NULL, SOCK_NONBLOCK)) >= 0; }
static void hear(void) {
    const size_t have = strlen(heard);
    const ssize_t n = visited() ? recv(peer, heard + have, sizeof heard - 1 - have, 0) : 0;
    if (n > 0) heard[have + (size_t)n] = 0;
}
static void set_session(void) {
    snprintf(name, sizeof name, "/tmp/totk-launcher-report-check-%d", (int)getpid());
    setenv("RL_SESSION", name, 1);
}
#endif

static bool hears(const char *text, int ms) {   // waits for it
    for (; ms > 0; ms -= 20, plat_sleep_ms(20)) {
        hear();
        if (strstr(heard, text)) return true;
    }
    return false;
}
static int times(const char *text) {
    int n = 0;
    for (const char *p = heard; (p = strstr(p, text)); p++) n++;
    return n;
}

int main(void) {
    set_session();
    serve();
    on = 0;
    launcher_report_frame();
    plat_sleep_ms(400);
    CHECK(!notice && !visited());   // off: no thread, no pipe
    on = 1, unlocked[0] = 2;
    launcher_report_frame();
    plat_sleep_ms(900);
    CHECK(notice == 1 && !visited());   // asked for, but the player has not seen the notice yet
    launcher_report_noticed();
    CHECK(hears("\"name\":\"", 3000));
    CHECK(!strncmp(heard, "{\"v\":1,\"type\":\"hello\",\"version\":\"9.9.9\",\"memory\":false}\n", 55));
    char line[200];
    snprintf(line, sizeof line, "{\"v\":1,\"type\":\"event\",\"name\":\"%s\",\"frame\":77,\"earlier\":true}\n", ach_defs[0].id);
    CHECK(strstr(heard, line) && times("\"event\"") == 1);
    unlocked[3] = 1, loads = 1, cheated = 1;
    snprintf(line, sizeof line, "\"name\":\"%s\",\"frame\":77,\"earlier\":false}\n", ach_defs[3].id);
    CHECK(hears(line, 2000));
    plat_sleep_ms(600);
    hear();
    CHECK(times("\"event\"") == 2 && times("\"save_loaded\"") == 1 && times("\"casual\"") == 1 && times("\"hello\"") == 1);
    // The launcher starts again: it is told everything
    hang_up();
    heard[0] = 0;
    plat_sleep_ms(300);
    serve();
    CHECK(hears(line, 6000) && times("\"event\"") == 2 && times("\"hello\"") == 1);
    // Off again
    on = 0;
    plat_sleep_ms(600);
    heard[0] = 0, unlocked[5] = 1;
    plat_sleep_ms(600);
    hear();
    CHECK(!heard[0]);
    hang_up();
    puts(failed ? "launcher report: FAILED" : "launcher report: passed");
    return failed;
}
