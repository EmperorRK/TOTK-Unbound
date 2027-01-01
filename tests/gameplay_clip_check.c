// Exercise the real video/audio rings and both writers on a deterministic clock. The
// encoder's input is synthetic and the two writer threads run synchronously in this test.
#include <assert.h>
#include "problem_report.c"

static unsigned version;
static int reports, clips, encoders, toast, fail_write, reenter_clip, opened_clips;
static const char *clip_res = "720p";
static const char *clip_quality = "medium";
static int clip_fps = 15, clip_time = 20, clip_audio = 1;
static uint64_t now = 1000000000ull;
static int picture;

const char *cfg_get(const char *name) { return NULL; }
const char *cfg_value(const char *name) {
    if (!strcmp(name, "TOTK_SCREENSHOT_CLIP_RES")) return clip_res;
    if (!strcmp(name, "TOTK_SCREENSHOT_CLIP_QUALITY")) return clip_quality;
    assert(0 && "unexpected cfg_value");
    return "";
}
int cfg_int(const char *name) {
    if (!strcmp(name, "TOTK_SCREENSHOT_CLIP_FPS")) return clip_fps;
    if (!strcmp(name, "TOTK_SCREENSHOT_CLIP_TIME")) return clip_time;
    assert(0 && "unexpected cfg_int");
    return 0;
}
unsigned cfg_version(void) { return version; }
int cfg_bool(const char *name) {
    if (!strcmp(name, "TOTK_PROBLEM_REC")) return reports;
    if (!strcmp(name, "TOTK_SCREENSHOT_CLIP_AUDIO")) return clip_audio;
    assert(!strcmp(name, "TOTK_SCREENSHOT_CLIPS"));
    return clips;
}
int plat_open_folder(const char *path) {
    if (strstr(path, "/clips")) opened_clips++;
    return 1;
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

static void play_fps(int seconds, int w, int h, int fps, int with_audio) {
    uint64_t start = now;
    if (with_audio) {
        float sound[240 * 2];
        for (int i = 0; i < 240; i++) sound[2*i] = sound[2*i+1] = i % 48 < 24 ? 0.25f : -0.25f;
        for (int i = 0; i < seconds * 200; i++)
            problem_report_audio(sound, 240, 2, 48000, start + (uint64_t)i * 5000000);
    }
    uint8_t *rgba = malloc((size_t)w * (size_t)h * 4);
    assert(rgba);
    for (int i = 0; i < seconds * fps; i++) {
        VidFrame f = {.w = w, .h = h, .frame = ++picture, .t_ns = start + (uint64_t)i * 1000000000ull / (uint64_t)fps};
        memset(rgba, picture % 256, (size_t)w * (size_t)h * 4);
        assert(enc_frame(rgba, &f) || !clips);
    }
    free(rgba);
    now += (uint64_t)seconds * 1000000000;
}

static void play_ex(int seconds, int w, int h, int with_audio) { play_fps(seconds, w, h, 15, with_audio); }
static void play(int seconds) { play_ex(seconds, 64, 48, 1); }

int main(void) {
    int mw = 0, mh = 0;
    settings(0, 0);
    assert(!encoders);
    // Problem recorder alone stays at 480p / 15 fps / adaptive quality
    settings(0, 1);
    problem_rec_size(&mw, &mh);
    assert(mw == 854 && mh == 480 && g_rec_fps == 15);
    settings(0, 0);
    // Clips with custom resolution / quality settings
    clip_res = "1080p"; clip_quality = "high"; clip_fps = 15; clip_time = 20; clip_audio = 1;
    settings(1, 0);
    problem_rec_size(&mw, &mh);
    assert(mw == 1920 && mh == 1080 && g_clip_quality == 88);
    clip_res = "720p"; clip_quality = "medium";
    settings(1, 0);
    problem_rec_size(&mw, &mh);
    assert(mw == 1280 && mh == 720 && g_clip_quality == 72);
    assert(gameplay_clip_open_folder() && opened_clips == 1);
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
    // 30 fps clip with audio disabled (video only even while audio chunks arrive)
    settings(0, 0);
    aud_clear();
    vid_clear(&g_clip_vid), vid_clear(&g_report_vid);
    clip_fps = 30; clip_time = 5; clip_audio = 0; clip_quality = "low";
    settings(1, 0);
    assert(g_clip_quality == 55 && g_rec_fps == 30 && !g_rec_audio);
    play_fps(2, 64, 48, 30, 1);
    gameplay_clip_request();
    assert(toast == UI_CLIP_SAVED);
    // 35 s clip length at 15 fps with audio: verifies >20 s video and audio ring retention
    settings(0, 0);
    aud_clear();
    clip_fps = 15; clip_time = 35; clip_audio = 1;
    settings(1, 0);
    play_fps(35, 64, 48, 15, 1);
    gameplay_clip_request();
    assert(toast == UI_CLIP_SAVED);
    // 60 fps 1 s clip with audio
    settings(0, 0);
    aud_clear();
    clip_fps = 60; clip_time = 10; clip_audio = 1;
    settings(1, 0);
    play_fps(1, 64, 48, 60, 1);
    gameplay_clip_request();
    assert(toast == UI_CLIP_SAVED);
    // Large 30 fps clips beside the problem recorder: the report still gets its own 480p, 15 fps video
    settings(0, 0);
    aud_clear();
    vid_clear(&g_clip_vid), vid_clear(&g_report_vid);
    clip_fps = 30; clip_time = 5;
    settings(1, 1);
    play_fps(3, 1280, 720, 30, 1);
    gameplay_clip_request();
    assert(toast == UI_CLIP_SAVED);
    problem_report_request(0);
    assert(toast == UI_REPORT_TOAST_SAVED);
    assert(g_clip_vid.n == 90 && g_report_vid.n == 45);
    // Clips off drops only the clip frames
    settings(0, 1);
    vid_clear(&g_clip_vid);
    assert(!g_clip_vid.n && !g_clip_vid.bytes && g_report_vid.n == 45);
    // The size limit drops the oldest frames and keeps the count of bytes right
    for (int i = 0; i < 5; i++) {
        VidFrame f = {.jpg = malloc(100), .n = 100, .w = 8, .h = 8, .frame = (uint64_t)i, .t_ns = now + (uint64_t)i};
        assert(vid_push(&g_clip_vid, &f, KEEP_NS, 300) == (i >= 3));
    }
    assert(g_clip_vid.n == 3 && g_clip_vid.bytes == 300 && g_clip_vid.f[g_clip_vid.head].frame == 2);
    settings(0, 0);
    return 0;
}
