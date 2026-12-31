// Exercise the real video/audio rings and both writers on a deterministic clock. The
// encoder's input is synthetic and the two writer threads run synchronously in this test.
#include <assert.h>
#include "problem_report.c"

static unsigned version;
static int reports, clips, encoders, toast, fail_write, reenter_clip;
static uint64_t now = 1000000000ull;
static int picture;

const char *cfg_get(const char *name) { return NULL; }
unsigned cfg_version(void) { return version; }
int cfg_bool(const char *name) {
    if (!strcmp(name, "TOTK_PROBLEM_REC")) return reports;
    assert(!strcmp(name, "TOTK_SCREENSHOT_CLIPS"));
    return clips;
}
uint64_t kern_now_ns(void) { return now; }
uint64_t plat_now_ns(void) { return now; }
void plat_local_time(struct tm *out) { *out = (struct tm){.tm_year = 126, .tm_mon = 11, .tm_mday = 28}; }
void plat_mutex_lock(PlatMutex *m) {}
void plat_mutex_unlock(PlatMutex *m) {}
void plat_sleep_ms(uint32_t ms) {}
void plat_thread_priority(int prio) {}
int plat_thread_spawn(PlatThreadFn fn, void *arg, const char *name, size_t stack) {
    if (fn == enc_main) encoders++;
    else {
        if (fn == clip_main && reenter_clip) {
            reenter_clip = 0;
            gameplay_clip_request();
            assert(toast == UI_CLIP_BUSY);
        }
        fn(arg);
    }
    return 1;
}
uint32_t vk_recvid_newest(void) { return 0; }
int vk_recvid_read(uint32_t seq, uint8_t *rgba, int *w, int *h, uint64_t *t, uint64_t *frame) { return 0; }
void menu_toast(int id, int ms) { toast = id; }
void rt_log(const char *fmt, ...) {}
const char *rt_log_path(void) { return NULL; }
const char rt_port_version[] = "test";
const int rt_game_version = 143;
int frame_step_player_pos(float xyz[3]) { return 0; }
int64_t frame_step_world_us(void) { return -1; }
int mods_count(void) { return 0; }
ModInfo *mods_at(int i) { return NULL; }
int heap_meter_tex(uint64_t *used, uint64_t *peak, uint64_t *size) {
    *used = 537ull << 20, *peak = 550ull << 20, *size = 559ull << 20;
    return 1;
}
int sysinfo_text(char *buf, size_t cap) {
    return snprintf(buf, cap, "  COOP_PASSWORD = x\n  TOTK_COOP_HOST=example.lan (environment)\n  COOP_MODE = join\n");
}
size_t plat_getenv(const char *name, char *out, size_t cap) { return 0; }
int plat_exe_path(char *out, size_t cap) { return snprintf(out, cap, "game/totk.exe") < (int)cap; }
int64_t plat_file_size(const char *path) { return -1; }
PlatFile *plat_file_open_shared(const char *path) { return NULL; }
void plat_file_close(PlatFile *file) {}
int64_t plat_file_pread(PlatFile *file, void *buf, uint32_t n, uint64_t off) { return -1; }
uint8_t *plat_file_read(const char *path, uint64_t *size) { return NULL; }
void plat_file_mkdir_p(const char *path) {}
int plat_file_exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}
int plat_file_write_atomic(const char *path, const void *data, size_t n) {
    if (fail_write) return 0;
    FILE *f = fopen(path, "wb");
    assert(f && fwrite(data, 1, n, f) == n);
    return !fclose(f);
}

static void settings(int clip_on, int report_on) {
    clips = clip_on;
    reports = report_on;
    version++;
    problem_rec_due(now);
    assert(problem_rec_active() == (clips || reports));
}

static void play_ex(int seconds, int w, int h, int with_audio) {
    uint64_t start = now;
    if (with_audio) {
        float sound[240 * 2];
        for (int i = 0; i < 240; i++) sound[2*i] = sound[2*i+1] = i % 48 < 24 ? 0.25f : -0.25f;
        for (int i = 0; i < seconds * 200; i++)
            problem_report_audio(sound, 240, 2, 48000, start + (uint64_t)i * 5000000);
    }
    uint8_t *rgba = malloc((size_t)w * (size_t)h * 4);
    assert(rgba);
    for (int i = 0; i < seconds * 15; i++) {
        VidFrame f = {.w = w, .h = h, .frame = ++picture, .t_ns = start + (uint64_t)i * 1000000000 / 15};
        memset(rgba, picture % 256, (size_t)w * (size_t)h * 4);
        f.n = jpeg_encode_rgba(rgba, f.w, f.h, (size_t)f.w * 4, 80, &f.jpg);
        assert(f.n);
        vid_push(&f);
    }
    free(rgba);
    now += (uint64_t)seconds * 1000000000;
}

static void play(int seconds) { play_ex(seconds, 64, 48, 1); }

int main(void) {
    settings(0, 0);
    assert(!encoders);
    settings(1, 0);
    gameplay_clip_request();
    assert(toast == UI_CLIP_EMPTY);
    // Video-only clip before any audio arrives (aud->rate == 0)
    play_ex(1, 64, 48, 0);
    gameplay_clip_request();
    assert(toast == UI_CLIP_SAVED);
    // Short buffer with audio (2 s) after re-enabling clips for a clean window
    settings(0, 0);
    settings(1, 0);
    play(2);
    gameplay_clip_request();
    assert(toast == UI_CLIP_SAVED);
    problem_report_frame(1, now, 16666667, NULL);
    problem_report_request(0);
    assert(toast == UI_REPORT_TOAST_SAVED_NO_VIDEO);
    play(24);   // wrap both rings
    gameplay_clip_request();
    assert(toast == UI_CLIP_SAVED);
    settings(1, 1);
    play(1);
    problem_report_request(0);
    assert(toast == UI_REPORT_TOAST_SAVED);
    fail_write = 1;
    gameplay_clip_request();
    assert(toast == UI_CLIP_FAILED);
    fail_write = 0;
    reenter_clip = 1;
    gameplay_clip_request();
    assert(toast == UI_CLIP_SAVED);
    settings(0, 1);
    play(1);
    settings(1, 1);
    play(1);
    gameplay_clip_request();
    assert(toast == UI_CLIP_SAVED && encoders == 1);
    // Gap in presents and audio: 1 s play, 1 s pause, 1 s play -> 3 s clip with held frame and silent gap
    settings(0, 0);
    aud_clear();
    settings(1, 0);
    play(1);
    now += 1000000000ull;
    play(1);
    gameplay_clip_request();
    assert(toast == UI_CLIP_SAVED);
    // Resolution change mid-buffer: keeps only the newest continuous 80x48 run (1 s)
    play_ex(1, 80, 48, 1);
    gameplay_clip_request();
    assert(toast == UI_CLIP_SAVED);
    settings(0, 0);
    return 0;
}
