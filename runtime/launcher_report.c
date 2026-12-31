// RecompLauncher's achievements (launcher_report.h): lines of JSON over the pipe or socket the launcher names in RL_SESSION,
// on this PC only. The lines, as Savage Wind Recomp's docs/LAUNCHER-ACHIEVEMENTS.md describes them:
//
//   hello        the port's version, and that there is no console memory to read
//   event        an achievement's id, the picture's number, and `earlier` when a loaded save had it already
//   save_loaded  a save was loaded, and the picture's number
//   casual       a cheat was used in this run
//
// Nothing is opened before the notice about it has been on screen for its whole time. A thread of its own does all of it, so a
// launcher that does not answer holds nothing else up. It keeps no queue: what is unlocked and not yet told is what to tell.
#ifndef _WIN32
#define _GNU_SOURCE
#endif
#include "launcher_report.h"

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
#include "modules.h"
#include "platform/platform.h"

enum { LOOK_MS = 250, RETRY_LOOKS = 8 };
static _Atomic int noticed;

// ---- the line to the launcher

#ifdef _WIN32
#include <windows.h>
typedef HANDLE Link;
#define NO_LINK INVALID_HANDLE_VALUE

// Only a pipe of this PC: "\\.\pipe\<name>". The launcher may ask who the game is, not act in its name.
static Link link_open(const char *name) {
    static const char kPipe[] = "\\\\.\\pipe\\";
    if (strncmp(name, kPipe, sizeof kPipe - 1)) return NO_LINK;
    return CreateFileA(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, NULL);
}
static void link_close(Link l) { CloseHandle(l); }
static bool link_write(Link l, const char *text, size_t n) {
    DWORD done = 0;
    return WriteFile(l, text, (DWORD)n, &done, NULL) && done == n;
}
static bool link_drain(Link l) {   // answers are not used, but must not fill the pipe
    char sink[512];
    DWORD waiting = 0, got = 0;
    while (PeekNamedPipe(l, NULL, 0, NULL, &waiting, NULL)) {
        if (!waiting) return true;
        if (!ReadFile(l, sink, waiting < sizeof sink ? waiting : sizeof sink, &got, NULL)) return false;
    }
    return false;
}
#else
#include <errno.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
typedef int Link;
#define NO_LINK (-1)

static Link link_open(const char *name) {
    struct sockaddr_un at = {.sun_family = AF_UNIX};
    if (name[0] != '/' || strlen(name) >= sizeof at.sun_path) return NO_LINK;
    strcpy(at.sun_path, name);
    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd >= 0 && connect(fd, (struct sockaddr *)&at, sizeof at)) {
        close(fd);
        return NO_LINK;
    }
    return fd;
}
static void link_close(Link l) { close(l); }
static bool link_write(Link l, const char *text, size_t n) {
    while (n) {
        const ssize_t done = send(l, text, n, MSG_NOSIGNAL);
        if (done < 0 && errno == EINTR) continue;
        if (done <= 0) return false;
        text += done, n -= (size_t)done;
    }
    return true;
}
static bool link_drain(Link l) {
    char sink[512];
    ssize_t got;
    while ((got = recv(l, sink, sizeof sink, MSG_DONTWAIT)) > 0) {}
    return got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR);
}
#endif

__attribute__((format(printf, 2, 3))) static bool say(Link l, const char *fmt, ...) {
    char line[256];
    va_list a;
    va_start(a, fmt);
    const int n = vsnprintf(line, sizeof line, fmt, a);
    va_end(a);
    return n > 0 && n < (int)sizeof line && link_write(l, line, (size_t)n);
}

// ---- what to tell

static struct { bool event[ACH_MOST], casual; uint32_t loads; } told;

static bool tell_news(Link l) {
    const unsigned long long frame = gfx_presents_shown();
    if (ach_cheated() && !told.casual) {
        if (!say(l, "{\"v\":1,\"type\":\"casual\",\"reason\":\"cheats\"}\n")) return false;
        told.casual = true;
    }
    const uint32_t loads = fs_save_load_count();
    if (loads != told.loads) {
        if (!say(l, "{\"v\":1,\"type\":\"save_loaded\",\"frame\":%llu}\n", frame)) return false;
        told.loads = loads;
    }
    for (int i = 0; i < ach_count; i++) {
        AchState s;
        ach_state(i, &s);
        if (!s.at || told.event[i]) continue;
        if (!say(l, "{\"v\":1,\"type\":\"event\",\"name\":\"%s\",\"frame\":%llu,\"earlier\":%s}\n", ach_defs[i].id, frame, s.found ? "true" : "false"))
            return false;
        told.event[i] = true;
    }
    return link_drain(l);
}

static bool wanted(void) { return cfg_bool("TOTK_ACHIEVEMENTS") && cfg_bool("TOTK_ACH_REPORT"); }

static void run(void *session) {
    Link l = NO_LINK;
    bool asked = false;
    for (int wait = 0;; plat_sleep_ms(LOOK_MS)) {
        if (!wanted()) {
            if (l != NO_LINK) link_close(l), l = NO_LINK, rt_log("achievements: no longer reported to RecompLauncher");
            asked = false, atomic_store(&noticed, 0);
        } else if (!asked) {
            asked = ach_note_push(ACH_NOTE_REPORTED, 0);
        } else if (atomic_load(&noticed)) {
            if (l == NO_LINK && wait-- <= 0) {
                wait = RETRY_LOOKS;
                l = link_open(session);
                if (l != NO_LINK) {
                    memset(&told, 0, sizeof told);   // a launcher that was started again knows nothing
                    rt_log("achievements: reported to RecompLauncher");
                    if (!say(l, "{\"v\":1,\"type\":\"hello\",\"version\":\"%s\",\"memory\":false}\n", rt_port_label)) link_close(l), l = NO_LINK;
                }
            }
            if (l != NO_LINK && !tell_news(l)) link_close(l), l = NO_LINK;
        }
    }
}

void launcher_report_noticed(void) { atomic_store(&noticed, 1); }

void launcher_report_frame(void) {
    static bool started;
    if (started || !wanted()) return;
    started = true;
    char *session = getenv("RL_SESSION");
    if (session && *session && !plat_thread_spawn(run, session, "launcher report", 0)) rt_log("achievements: no thread to report them");
}
