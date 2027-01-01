// Files on Linux and macOS (plat_file.h, platform.h). A PlatFile or PlatAppend pointer is the descriptor plus one, so 0 stays NULL.
#include "plat_posix.h"
#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#ifdef __linux__
#include <linux/fs.h>
#include <sys/syscall.h>
#endif

#include "plat_file.h"

#ifdef __APPLE__
const int plat_os_folds_case = 1;   // of most volumes
#define O_DIRECT 0                  // plat_os_open asks for it in another way
#define MODIFIED st_mtimespec
#define CHANGED st_ctimespec
#else
const int plat_os_folds_case = 0;
#define MODIFIED st_mtim
#define CHANGED st_ctim
#endif

// ---- errors
static __thread int last_error;   // of this thread's last failed plat_fs_* call
int plat_fs_os_error(void) { return last_error; }

static int failed_with(int e) {
    last_error = e;
    switch (e) {
    case ENOENT: case ENOTDIR: return PLAT_FS_NOT_FOUND;
    case EEXIST: return PLAT_FS_EXISTS;
    case ENOTEMPTY: return PLAT_FS_NOT_EMPTY;
    case EBUSY: case ETXTBSY: return PLAT_FS_BUSY;
    case EXDEV: return PLAT_FS_XDEV;
    }
    return PLAT_FS_ERROR;
}
static int done(int result) { return result ? failed_with(errno) : PLAT_FS_OK; }   // of a call that returns 0 when it worked

// Repeats a call that a signal cut short.
#define RETRY(call) ({ __typeof__(call) r_; do r_ = (call); while (r_ < 0 && errno == EINTR); r_; })

// ---- paths
int plat_full_path(const char *path, char *out, size_t cap) {
    char here[PATH_MAX] = "";
    if (*path != '/' && !getcwd(here, sizeof here)) return 0;
    return (size_t)snprintf(out, cap, "%s%s%s", here, *path == '/' ? "" : "/", path) < cap;
}

int plat_temp_dir(char *out, size_t cap) {
    const char *set = getenv("TMPDIR"), *dir = set && *set ? set : "/tmp";
    int n = (int)strlen(dir);
    while (n > 1 && dir[n - 1] == '/') n--;
    return (size_t)snprintf(out, cap, "%.*s", n, dir) < cap;
}

// ---- open files
static int descriptor(const void *f) { return (int)(intptr_t)f - 1; }
static void *pointer(int fd) { return (void *)(intptr_t)(fd + 1); }

PlatFile *plat_os_open(const char *path, int how, int *err) {
    static const int access[] = {O_RDONLY, O_RDONLY, O_WRONLY, O_RDWR};
    int flags = O_CLOEXEC | access[how & (OPEN_READ | OPEN_WRITE)] | (how & OPEN_NEW ? O_CREAT | O_EXCL : 0) | (how & OPEN_EMPTY ? O_CREAT | O_TRUNC : 0) |
                (how & OPEN_ANY ? O_CREAT : 0) | (how & OPEN_UNCACHED ? O_DIRECT : 0);
    int fd = RETRY(open(path, flags | O_NONBLOCK, 0644));   // without waiting for the other end of a pipe
    struct stat st;
    if (fd >= 0 && (fstat(fd, &st) || !S_ISREG(st.st_mode))) {   // a folder opens too
        close(fd);
        fd = -1;
        errno = ENOENT;
    }
#ifdef __APPLE__
    if (fd >= 0 && how & OPEN_UNCACHED) fcntl(fd, F_NOCACHE, 1);
#endif
    if (fd >= 0) return pointer(fd);
    int why = failed_with(errno);
    if (err) *err = why;
    return NULL;
}

void plat_file_close(PlatFile *f) {
    if (f) close(descriptor(f));
}

int64_t plat_file_pread(PlatFile *f, void *buf, uint32_t n, uint64_t off) {
    ssize_t got = RETRY(pread(descriptor(f), buf, n, (off_t)off));
#ifdef __APPLE__   // the write watch may have closed a page. A long read is never done between two scans, so none closes until it is over
    if (got < 0 && errno == EFAULT) {
        plat_mem_keep_open((uintptr_t)buf, n);
        got = RETRY(pread(descriptor(f), buf, n, (off_t)off));
        int why = errno;
        plat_mem_keep_open(0, 0);
        errno = why;
    } else if (got > 0) plat_mem_open((uintptr_t)buf, (uint64_t)got);   // past the cache the disk writes by itself, also into a page closed meanwhile
#endif
    return got >= 0 ? got : errno == EFAULT ? -2 : -1;
}
int64_t plat_file_pwrite(PlatFile *f, const void *buf, uint32_t n, uint64_t off) { return RETRY(pwrite(descriptor(f), buf, n, (off_t)off)); }
int plat_file_set_size(PlatFile *f, uint64_t size) { return done(RETRY(ftruncate(descriptor(f), (off_t)size))); }
#ifdef __APPLE__   // fsync leaves it in the disk's own memory there, which a power cut empties. Not every file system can do more
static _Thread_local struct { int on, n; struct { char *from, *to; } waits[8]; } batch;
static int to_disk(int fd) {
    if (batch.on) return RETRY(fsync(fd));
    return RETRY(fcntl(fd, F_FULLFSYNC)) < 0 ? RETRY(fsync(fd)) : 0;
}
// A barrier on the last file written orders what every fsync before it handed over ahead of what follows.
static void batch_rename(void) {
    int fd = batch.n ? open(batch.waits[batch.n - 1].from, O_RDONLY | O_CLOEXEC) : -1;
    if (fd >= 0) {
        if (RETRY(fcntl(fd, F_BARRIERFSYNC)) < 0) RETRY(fcntl(fd, F_FULLFSYNC));
        close(fd);
    }
    for (int i = 0; i < batch.n; i++) {
        if (rename(batch.waits[i].from, batch.waits[i].to)) unlink(batch.waits[i].from);
        free(batch.waits[i].from), free(batch.waits[i].to);
    }
    batch.n = 0;
}
void plat_file_batch_begin(void) { batch.on = 1; }
void plat_file_batch_end(void) { batch_rename(), batch.on = 0; }
#else
static int to_disk(int fd) { return RETRY(fsync(fd)); }
#endif
int plat_file_fsync(PlatFile *f) { return !to_disk(descriptor(f)); }
int plat_file_sync(FILE *f) { return !fflush(f) && !to_disk(fileno(f)); }

static PlatFileId id_of(const struct stat *st) {
    return (PlatFileId){(uint64_t)st->st_dev, st->st_ino, (uint64_t)st->st_size, (uint64_t)st->MODIFIED.tv_sec * 1000000000u + (uint64_t)st->MODIFIED.tv_nsec,
                        (uint64_t)st->CHANGED.tv_sec * 1000000000u + (uint64_t)st->CHANGED.tv_nsec};
}
int plat_file_id(PlatFile *f, PlatFileId *out) {
    struct stat st;
    if (fstat(descriptor(f), &st)) return 0;
    *out = id_of(&st);
    return 1;
}

const void *plat_file_map(PlatFile *f) {
    struct stat st;
    void *view = fstat(descriptor(f), &st) ? MAP_FAILED : mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_SHARED, descriptor(f), 0);
    return view == MAP_FAILED ? NULL : view;
}

int plat_os_lock(PlatFile *f, int *busy) {   // the lock belongs to the open file and ends with it, however this process ends
    if (!RETRY(flock(descriptor(f), LOCK_EX | LOCK_NB))) return 1;
    *busy = errno == EWOULDBLOCK;
    return 0;
}

// ---- a file that only grows: O_APPEND finds the end and writes there in one step
PlatAppend *plat_append_open(const char *path) {
    int fd = RETRY(open(path, O_WRONLY | O_CREAT | O_TRUNC | O_APPEND | O_CLOEXEC, 0644));
    return fd < 0 ? NULL : pointer(fd);
}
int plat_append_write(PlatAppend *f, const void *data, size_t n) { return RETRY(write(descriptor(f), data, n)) == (ssize_t)n; }

// ---- names
int plat_os_info(const char *path, PlatOsInfo *out) {
    struct stat st;
    if (stat(path, &st)) return 0;
    *out = (PlatOsInfo){S_ISDIR(st.st_mode), (uint64_t)st.st_size, st.MODIFIED.tv_sec};
    return 1;
}

static int kind_of(const struct stat *st) { return S_ISLNK(st->st_mode) ? PLAT_FS_LINK : S_ISDIR(st->st_mode) ? PLAT_FS_DIR : PLAT_FS_FILE; }
int plat_fs_kind(const char *path) {
    struct stat st;
    return lstat(path, &st) ? PLAT_FS_MISSING : kind_of(&st);
}
int plat_fs_links(const char *path) {
    struct stat st;
    return stat(path, &st) ? 0 : (int)st.st_nlink;
}

// A new name takes the place of a read-only file here, where only the folder's permissions count. The player who marked
// it so meant it to stay, as it does on Windows.
int plat_os_writable(const char *path) { return !access(path, W_OK) || errno == ENOENT; }
int plat_file_set_readonly(const char *path, int on) {
    struct stat st;
    if (stat(path, &st)) return 0;
    mode_t write = S_IWUSR | S_IWGRP | S_IWOTH, mode = st.st_mode & 07777;
    return !chmod(path, on ? mode & ~write : mode | S_IWUSR);
}

void plat_fs_sync_dir(const char *path) {
    int fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return;
    to_disk(fd);
    close(fd);
}
static void sync_parent(const char *path) {   // where a changed name is recorded
    char dir[PATH_MAX];
    const char *slash = strrchr(path, '/');
    int n = !slash ? 0 : slash == path ? 1 : (int)(slash - path);
    if ((size_t)snprintf(dir, sizeof dir, "%.*s", n ? n : 1, n ? path : ".") < sizeof dir) plat_fs_sync_dir(dir);
}

int plat_os_replace(const char *from, const char *to, int durable) {
#ifdef __APPLE__
    if (batch.on) {
        if (batch.n == (int)(sizeof batch.waits / sizeof *batch.waits)) batch_rename();
        char *a = strdup(from), *b = a ? strdup(to) : NULL;
        if (b) return batch.waits[batch.n].from = a, batch.waits[batch.n].to = b, batch.n++, 1;
        free(a);
    }
#endif
    if (rename(from, to)) return 0;
    if (durable) sync_parent(to);
    return 1;
}

// A rename replaces what has the new name unless it is told not to. A file system that cannot be told is asked before,
// and only a program that takes the name in between could lose by it.
#ifdef __APPLE__
static int rename_to_new(const char *from, const char *to) { return renamex_np(from, to, RENAME_EXCL); }
#else
static int rename_to_new(const char *from, const char *to) { return (int)syscall(SYS_renameat2, AT_FDCWD, from, AT_FDCWD, to, RENAME_NOREPLACE); }
#endif
int plat_fs_rename(const char *from, const char *to, int durable) {
    if (rename_to_new(from, to)) {
        if (errno != EINVAL && errno != ENOSYS && errno != ENOTSUP) return failed_with(errno);
        if (plat_fs_kind(to) != PLAT_FS_MISSING) return failed_with(EEXIST);
        if (rename(from, to)) return failed_with(errno);
    }
    if (durable) {
        sync_parent(from);
        sync_parent(to);
    }
    return PLAT_FS_OK;
}

void plat_file_delete(const char *path) { unlink(path); }
int plat_fs_unlink(const char *path) { return done(unlink(path)); }
int plat_fs_mkdir(const char *path) { return done(mkdir(path, 0755)); }
int plat_fs_rmdir(const char *path) { return done(plat_fs_kind(path) == PLAT_FS_LINK ? unlink(path) : rmdir(path)); }
int plat_fs_link(const char *existing, const char *path) { return done(link(existing, path)); }

int plat_fs_space(const char *path, uint64_t *free_bytes, uint64_t *total_bytes) {
    struct statvfs v;
    if (statvfs(path, &v)) return 0;
    *free_bytes = (uint64_t)v.f_frsize * v.f_bavail;
    *total_bytes = (uint64_t)v.f_frsize * v.f_blocks;
    return 1;
}

void plat_fs_busy_reason(const char *dir, char *out, size_t cap) {   // an open file stops no rename here
    (void)dir;
    if (cap) *out = 0;
}

// ---- lists. Exactly one of the two callbacks is set.
static int list(const char *dir, int (*sized)(const char *, int, uint64_t, void *), int (*named)(const char *, int, const PlatFileId *, void *), void *ctx) {
    DIR *d = opendir(dir);
    if (!d) return failed_with(errno);
    int result = PLAT_FS_OK;
    for (int go = 1; go;) {
        struct stat st;
        errno = 0;   // the only way to tell the end from an error
        const struct dirent *e = readdir(d);
        if (!e) {
            if (errno) result = failed_with(errno);
            break;
        }
        const char *name = e->d_name;
        if (!strcmp(name, ".") || !strcmp(name, "..")) continue;
        if (fstatat(dirfd(d), name, &st, AT_SYMLINK_NOFOLLOW)) {
            if (errno == ENOENT) continue;   // deleted since the folder was read
            result = failed_with(errno);
            break;
        }
        int kind = kind_of(&st);
        if (sized) go = sized(name, kind, kind == PLAT_FS_FILE ? (uint64_t)st.st_size : 0, ctx);
        else {
            // what cannot be opened gets no identity: the caller tries, and reports it
            PlatFileId id = id_of(&st);
            go = named(name, kind, S_ISREG(st.st_mode) && !faccessat(dirfd(d), name, R_OK, 0) ? &id : NULL, ctx);
        }
    }
    closedir(d);
    return result;
}
int plat_fs_list(const char *dir, int (*cb)(const char *name, int kind, uint64_t size, void *ctx), void *ctx) { return list(dir, cb, NULL, ctx); }
int plat_fs_list_ids(const char *dir, int (*cb)(const char *name, int kind, const PlatFileId *id, void *ctx), void *ctx) { return list(dir, NULL, cb, ctx); }
