#define _POSIX_C_SOURCE 200809L
#include "cache.h"
#include "internal/sha256.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define DIR_FLAGS (O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)
#define FILE_FLAGS (O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK)

static int fail(int error) {
    errno = error;
    return -1;
}

static int close_error(int fd, int error) {
    close(fd);
    return fail(error);
}

static int check(int fd, bool directory) {
    struct stat st;
    if (fstat(fd, &st) < 0) return -1;
    mode_t unsafe = S_ISUID | S_ISGID | S_IRWXG | S_IRWXO;
    if (st.st_uid != geteuid() || (st.st_mode & unsafe)) return fail(EPERM);
    if (directory ? !S_ISDIR(st.st_mode) : !S_ISREG(st.st_mode) || st.st_nlink != 1)
        return fail(EPERM);
    return 0;
}

static int checked(int fd, bool directory) {
    if (fd < 0) return -1;
    if (check(fd, directory) < 0) return close_error(fd, errno);
    return fd;
}

int rdc_cache_open_at(int parent, const char *leaf) {
    if (!leaf || !*leaf || strchr(leaf, '/') || !strcmp(leaf, ".") || !strcmp(leaf, ".."))
        return fail(EINVAL);
    if (mkdirat(parent, leaf, 0700) < 0 && errno != EEXIST) return -1;
    return checked(openat(parent, leaf, DIR_FLAGS), true);
}

static const char *artifact(const RdcCacheKey *key) {
    if (!key || key->text[sizeof key->text - 1] || memcmp(key->text, "c1-", 3) ||
        strspn(key->text + 7, "0123456789abcdef") != 64) return NULL;
    if (!memcmp(key->text + 3, "bin-", 4)) return "a.out";
    if (!memcmp(key->text + 3, "obj-", 4)) return "rodeo_rt.o";
    return NULL;
}

static int write_all(int fd, const char *p, size_t n) {
    while (n) {
        ssize_t count = write(fd, p, n);
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) return -1;
        if (!count) return fail(EIO);
        p += count;
        n -= (size_t)count;
    }
    return 0;
}

/* Bind the exact artifact bytes to the requested fixed-width key. Read
 * through the same descriptor we return, without changing its offset. */
static int checksum(const RdcCacheKey *key, int src, int dst, char hex[65]) {
    struct stat st;
    if (fstat(src, &st) < 0) return -1;
    if (!S_ISREG(st.st_mode) || st.st_size <= 0 ||
        (key->text[3] == 'b' && !(st.st_mode & S_IXUSR)))
        return fail(dst < 0 ? ENOENT : EINVAL);
    Sha256 s = initial;
    update(&s, key->text, sizeof key->text - 1);
    char buf[16384];
    off_t pos = 0;
    for (;;) {
        ssize_t n = pread(src, buf, sizeof buf, pos);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return -1;
        if (!n) break;
        if (n > st.st_size - pos) return fail(EIO);
        if (!update(&s, buf, (size_t)n)) return fail(EOVERFLOW);
        if (dst >= 0 && write_all(dst, buf, (size_t)n) < 0) return -1;
        pos += n;
    }
    if (pos != st.st_size) return fail(EIO);
    finish(&s, hex);
    return 0;
}

static int lookup(int dir, const RdcCacheKey *key, const char *name) {
    int meta = checked(openat(dir, "sha256", O_RDONLY | FILE_FLAGS), false);
    if (meta < 0) return -1;
    char stored[65], actual[65];
    size_t used = 0;
    while (used < sizeof stored) {
        ssize_t n = read(meta, stored + used, sizeof stored - used);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return close_error(meta, errno);
        if (!n) break;
        used += (size_t)n;
    }
    close(meta);
    if (used != 64) return fail(ENOENT);

    int fd = checked(openat(dir, name, O_RDONLY | FILE_FLAGS), false);
    if (fd < 0) return -1;
    if (checksum(key, fd, -1, actual) < 0) return close_error(fd, errno);
    if (memcmp(stored, actual, 64)) return close_error(fd, ENOENT);
    return fd;
}

int rdc_cache_lookup(int root, const RdcCacheKey *key) {
    const char *name = artifact(key);
    if (!name) return fail(EINVAL);
    if (check(root, true) < 0) return -1;
    int dir = checked(openat(root, key->text, DIR_FLAGS), true);
    if (dir < 0) return -1;
    int fd = lookup(dir, key, name);
    int error = errno;
    close(dir);
    errno = error;
    return fd;
}

/* Keep the lock inode stable. The kernel releases the lock on exit, even
 * after SIGKILL. Never steal a live writer's lock based on wall time. */
static int lock_key(int root, const RdcCacheKey *key) {
    char path[sizeof key->text + 5];
    snprintf(path, sizeof path, "%s.lock", key->text);
    int fd = checked(openat(root, path, O_RDWR | O_CREAT | FILE_FLAGS, 0600), false);
    if (fd < 0) return -1;
    struct flock lock = {.l_type = F_WRLCK, .l_whence = SEEK_SET};
    /* Match the reference driver's 1200 attempts at 25 ms intervals. */
    for (int attempt = 0; attempt < 1200; ++attempt) {
        if (fcntl(fd, F_SETLK, &lock) == 0) return fd;
        if (errno != EACCES && errno != EAGAIN && errno != EINTR)
            return close_error(fd, errno);
        struct timespec wait = {.tv_nsec = 25000000};
        while (nanosleep(&wait, &wait) < 0) {
            if (errno != EINTR) return close_error(fd, errno);
        }
    }
    return close_error(fd, ETIMEDOUT);
}

/* Only remove known private files of a stale entry. Never recurse or
 * follow a link. Unexpected directory contents make rmdir fail closed. */
static int discard(int root, const char *path, const char *name) {
    int dir = checked(openat(root, path, DIR_FLAGS), true);
    if (dir < 0) return errno == ENOENT ? 0 : -1;
    const char *files[] = {name, "sha256"};
    for (size_t i = 0; i < 2; ++i) {
        int fd = checked(openat(dir, files[i], O_RDONLY | FILE_FLAGS), false);
        if (fd < 0) {
            if (errno == ENOENT) continue;
            return close_error(dir, errno);
        }
        close(fd);
        if (unlinkat(dir, files[i], 0) < 0) return close_error(dir, errno);
    }
    close(dir);
    return unlinkat(root, path, AT_REMOVEDIR);
}

static int stage(int dir, const RdcCacheKey *key, const char *name, int source) {
    int flags = O_WRONLY | O_CREAT | O_EXCL | FILE_FLAGS;
    int fd = openat(dir, name, flags, key->text[3] == 'b' ? 0700 : 0600);
    if (fd < 0) return -1;
    char hex[65];
    if (checksum(key, source, fd, hex) < 0 || fsync(fd) < 0) return close_error(fd, errno);
    if (close(fd) < 0) return -1;
    fd = openat(dir, "sha256", flags, 0600);
    if (fd < 0) return -1;
    if (write_all(fd, hex, 64) < 0 || fsync(fd) < 0) return close_error(fd, errno);
    return close(fd);
}

static int publish_locked(int root, const RdcCacheKey *key, const char *name, int source) {
    int existing = rdc_cache_lookup(root, key);
    if (existing >= 0 || errno != ENOENT) return existing;

    char tmp[sizeof key->text + 4];
    snprintf(tmp, sizeof tmp, "%s.tmp", key->text);
    if (discard(root, tmp, name) < 0) return -1;
    int dir = rdc_cache_open_at(root, tmp);
    if (dir < 0) return -1;
    int fd = -1;
    if (stage(dir, key, name, source) == 0) fd = lookup(dir, key, name);
    int error = errno;
    close(dir);
    if (fd >= 0) {
        if (discard(root, key->text, name) == 0 && renameat(root, tmp, root, key->text) == 0)
            return fd;
        error = errno;
        close(fd);
    }
    discard(root, tmp, name);
    return fail(error);
}

int rdc_cache_publish(int root, const RdcCacheKey *key, int source) {
    const char *name = artifact(key);
    if (!name) return fail(EINVAL);
    if (check(root, true) < 0) return -1;
    int lock = lock_key(root, key);
    if (lock < 0) return -1;
    int fd = publish_locked(root, key, name, source);
    int error = errno;
    close(lock);
    errno = error;
    return fd;
}
