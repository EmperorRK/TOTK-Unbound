// What macOS knows and offers beside files and processes: this program's place, the user's language, the desktop, libraries,
// fonts, how busy the machine is (platform.h).
#include "plat_darwin.h"
#include <ApplicationServices/ApplicationServices.h>
#include <IOKit/IOKitLib.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <mach/mach.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <unistd.h>

#include <SDL3/SDL_clipboard.h>

// ---- this program
uintptr_t plat_exe_base(void) {
    Dl_info i;
    return dladdr((void *)plat_exe_base, &i) ? (uintptr_t)i.dli_fbase : 0;
}

int plat_module_of(uintptr_t addr, char *name, size_t cap, uintptr_t *base) {
    Dl_info i;
    if (!dladdr((void *)addr, &i) || !i.dli_fname) return 0;
    const char *slash = strrchr(i.dli_fname, '/');
    *base = (uintptr_t)i.dli_fbase;
    return (size_t)snprintf(name, cap, "%s", slash ? slash + 1 : i.dli_fname) < cap;
}

int plat_darwin_program(char *out, size_t cap) {
    char said[PATH_MAX], real[PATH_MAX];   // as it was started, maybe through links
    uint32_t n = sizeof said;
    return !_NSGetExecutablePath(said, &n) && realpath(said, real) && (size_t)snprintf(out, cap, "%s", real) < cap;
}

// Everything of ours lies beside the program: the game's files, totk.ini, saves, logs, caches. An application is signed and
// may lie where nobody can write, so there it all lies in the player's Application Support, beside a link to the program.
static char app_link[PATH_MAX];            // empty: this is no application
static void find_link(void *unused) {
    (void)unused;
    char real[PATH_MAX], there[PATH_MAX];
    const char *home = getenv("HOME");
    if (!home || *home != '/' || !plat_darwin_program(real, sizeof real) || !strstr(real, ".app/Contents/MacOS/")) return;
    if (snprintf(there, sizeof there, "%s/Library/Application Support/TOTK Unbound", home) >= (int)sizeof there - 8) return;
    plat_file_mkdir_p(there);
    strcat(there, "/totk");
    ssize_t n = readlink(there, app_link, sizeof app_link - 1);
    if (n < 0 || (size_t)n != strlen(real) || memcmp(app_link, real, (size_t)n)) {   // the first start, or the application was moved
        *app_link = 0;
        if (n >= 0) unlink(there);
        if (symlink(real, there)) return;
    }
    strcpy(app_link, there);
}
int plat_exe_path(char *out, size_t cap) {
    static PlatOnce once = PLAT_ONCE_INIT;
    plat_once(&once, find_link, NULL);
    return *app_link ? (size_t)snprintf(out, cap, "%s", app_link) < cap : plat_darwin_program(out, cap);
}

int plat_stderr_path(char *out, size_t cap) {
    struct stat st;
    char path[MAXPATHLEN];
    return !fstat(STDERR_FILENO, &st) && S_ISREG(st.st_mode) && !fcntl(STDERR_FILENO, F_GETPATH, path) && (size_t)snprintf(out, cap, "%s", path) < cap;
}

int plat_exe_dir_wide(wchar_t *out, size_t cap) {   // for NVIDIA's libraries, which this system does not have
    (void)out, (void)cap;
    return 0;
}

size_t plat_getenv(const char *name, char *out, size_t cap) {
    const char *v = getenv(name);
    size_t n = v ? strlen(v) : 0;
    if (!n || n >= cap) return 0;
    memcpy(out, v, n + 1);
    return n;
}
int plat_setenv(const char *name, const char *value) { return !(value ? setenv(name, value, 1) : unsetenv(name)); }

int plat_random(void *out, size_t n) {
    arc4random_buf(out, n);
    return 1;
}

// ---- the system
int plat_is_wine(void) { return 0; }

int plat_os_version(char *out, size_t cap) {   // "macOS 26.1 (25B78)"
    char version[32] = "", build[32] = "";
    size_t v = sizeof version - 1, b = sizeof build - 1;
    sysctlbyname("kern.osproductversion", version, &v, NULL, 0);
    sysctlbyname("kern.osversion", build, &b, NULL, 0);
    return (size_t)snprintf(out, cap, "macOS %s (%s)", version, build) < cap;
}

int plat_screen_size(int *w, int *h) {
    CGDisplayModeRef mode = CGDisplayCopyDisplayMode(CGMainDisplayID());
    if (!mode) return 0;
    *w = (int)CGDisplayModeGetPixelWidth(mode);
    *h = (int)CGDisplayModeGetPixelHeight(mode);
    CGDisplayModeRelease(mode);
    return *w > 0 && *h > 0;
}

static char ui_language[32], user_locale[32];
static void tag_of(CFStringRef name, char *tag, size_t room) {   // "en_US@calendar=japanese" is "en-US" as a tag
    if (!name || !CFStringGetCString(name, tag, (CFIndex)room, kCFStringEncodingUTF8)) *tag = 0;
    tag[strcspn(tag, "@")] = 0;
    for (char *c = tag; *c; c++)
        if (*c == '_') *c = '-';
}
static void ask_languages(void *unused) {
    (void)unused;
    CFArrayRef wanted = CFLocaleCopyPreferredLanguages();
    if (wanted && CFArrayGetCount(wanted)) tag_of(CFArrayGetValueAtIndex(wanted, 0), ui_language, sizeof ui_language);
    if (wanted) CFRelease(wanted);
    CFLocaleRef here = CFLocaleCopyCurrent();
    if (here) {
        tag_of(CFLocaleGetIdentifier(here), user_locale, sizeof user_locale);
        CFRelease(here);
    }
}
static const char *language(const char *which) {
    static PlatOnce once = PLAT_ONCE_INIT;
    plat_once(&once, ask_languages, NULL);
    return which;
}
const char *plat_ui_language(void) { return language(ui_language); }
const char *plat_user_locale(void) { return language(user_locale); }

// Fonts that come with the system, the first that is there. Where newer versions keep a font apart, an older one is left.
int plat_font_path(const char *lang, char *out, size_t cap) {
    static const char *const fonts[][4] = {
        {"ja", "ヒラギノ角ゴシック W3.ttc", "Hiragino Sans GB.ttc"},
        {"ko", "AppleSDGothicNeo.ttc", "Supplemental/AppleGothic.ttf"},
        {"zh-Hans", "Hiragino Sans GB.ttc", "STHeiti Light.ttc"},
        {"zh-Hant", "STHeiti Light.ttc", "Hiragino Sans GB.ttc"}};
    for (size_t l = 0; l < sizeof fonts / sizeof *fonts; l++) {
        if (strcmp(lang, fonts[l][0])) continue;
        if (plat_getenv("TOTK_MENU_FONT", out, cap) && plat_file_exists(out)) return 1;
        for (int i = 1; fonts[l][i]; i++)
            if ((size_t)snprintf(out, cap, "/System/Library/Fonts/%s", fonts[l][i]) < cap && plat_file_exists(out)) return 1;
    }
    return 0;
}

// ---- the desktop
int plat_clipboard_set(const char *utf8) { return SDL_SetClipboardText(utf8); }

static int open_apart(const char *what) { return plat_start_apart("/usr/bin/open", (char *[]){"open", (char *)what, NULL}, NULL); }
int plat_open_log(const char *path) {
    size_t n = strlen(path);
    return n > 4 && !strcmp(path + n - 4, ".log") && *path == '/' && plat_file_exists(path) && open_apart(path);
}
int plat_open_folder(const char *path) { return *path == '/' && plat_dir_exists(path) && open_apart(path); }   // "-a" would be an option
int plat_open_url(const char *url) { return !strncmp(url, "https://", 8) && open_apart(url); }   // it would also open a file named here

// ---- libraries
void *plat_lib_open(const char *name) { return dlopen(name, RTLD_NOW | RTLD_LOCAL); }
void *plat_lib_sym(void *lib, const char *name) { return lib ? dlsym(lib, name) : NULL; }
void plat_lib_error(char *out, size_t cap) {
    const char *why = dlerror();
    snprintf(out, cap, "%s", why ? why : "unknown error");
}
int plat_ngx_core_path(char *out, size_t cap) {
    (void)out, (void)cap;
    return 0;
}

// ---- how busy the machine is. Temperatures have no public interface.
struct PlatLoad {
    uint64_t idle, all, ours_ns, when;   // at the last call, idle and all in clock ticks; all is 0 before the first
};

PlatLoad *plat_load_open(const uint8_t *gpu_luid, int pci_bus) {
    (void)gpu_luid, (void)pci_bus;
    return calloc(1, sizeof(PlatLoad));
}
void plat_load_close(PlatLoad *l) { free(l); }

void plat_cpu_load(PlatLoad *l, float *total_pct, float *proc_pct, float *temp_c) {
    *total_pct = *proc_pct = *temp_c = -1;
    processor_cpu_load_info_t each;   // the sum over them (host_statistics64) is often an old one, kept for whoever asks again soon
    natural_t cpus;
    mach_msg_type_number_t n;
    static mach_port_t host;
    if (!host) host = mach_host_self();
    if (!l || host_processor_info(host, PROCESSOR_CPU_LOAD_INFO, &cpus, (processor_info_array_t *)&each, &n)) return;
    uint64_t idle = 0, all = 0, ours_ns = plat_process_cpu_ns(), now = plat_now_ns();
    for (natural_t c = 0; c < cpus; c++) {
        idle += each[c].cpu_ticks[CPU_STATE_IDLE];
        for (int i = 0; i < CPU_STATE_MAX; i++) all += each[c].cpu_ticks[i];
    }
    vm_deallocate(mach_task_self(), (vm_address_t)each, n * sizeof(integer_t));
    if (l->all && all > l->all && now > l->when) {
        *total_pct = (float)(100 * (1 - (double)(idle - l->idle) / (double)(all - l->all)));
        *proc_pct = (float)(100 * (double)(ours_ns - l->ours_ns) / ((double)(now - l->when) * plat_cpu_count()));
    }
    *l = (PlatLoad){idle, all, ours_ns, now};
}

static float number_in(CFDictionaryRef of, CFStringRef name) {
    CFNumberRef v = CFDictionaryGetValue(of, name);
    double d;
    return v && CFGetTypeID(v) == CFNumberGetTypeID() && CFNumberGetValue(v, kCFNumberDoubleType, &d) ? (float)d : -1;
}

// The graphics driver keeps its own count in the registry of devices. There is one GPU, and its memory is the machine's.
void plat_gpu_load(PlatLoad *l, float *load_pct, float *vram_used_mb) {
    *load_pct = *vram_used_mb = -1;
    if (!l) return;
    io_service_t gpu = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("IOAccelerator"));
    if (!gpu) return;
    CFDictionaryRef counts = IORegistryEntryCreateCFProperty(gpu, CFSTR("PerformanceStatistics"), kCFAllocatorDefault, 0);
    if (counts && CFGetTypeID(counts) == CFDictionaryGetTypeID()) {
        *load_pct = number_in(counts, CFSTR("Device Utilization %"));
        float bytes = number_in(counts, CFSTR("In use system memory"));
        if (bytes >= 0) *vram_used_mb = bytes / (1 << 20);
    }
    if (counts) CFRelease(counts);
    IOObjectRelease(gpu);
}
