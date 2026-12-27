#define _XOPEN_SOURCE 700
#include "toolchain.h"
#include "internal/sha256.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* tc01 | SHA256(CC) | fingerprint | two big-endian 16-bit lengths |
 * stdout | stderr | SHA256(all preceding bytes). Hashes are lowercase hex. */
enum { CC_ID = 4, FINGERPRINT = 68, LENGTHS = 132, DATA = 136 };

static int fail(int err) {
    errno = err;
    return -1;
}

static const char *compiler(void) {
    const char *cc = getenv("CC");
    return cc ? cc : "cc";
}

static void digest(const void *p, size_t n, char hex[65]) {
    Sha256 s = initial;
    update(&s, p, n);
    finish(&s, hex);
}

/* Select one executable, preserving empty PATH elements and literal CC
 * names. A permission error must not silently become an offline hit. */
static int resolve(const char *cc, char path[PATH_MAX]) {
    if (!*cc) return fail(EINVAL);
    const char *dirs = getenv("PATH");
    char fallback[PATH_MAX];
    if (strchr(cc, '/')) dirs = "";
    if (!dirs) {
        size_t n = confstr(_CS_PATH, fallback, sizeof fallback);
        if (!n || n > sizeof fallback) return fail(ENAMETOOLONG);
        dirs = fallback;
    }
    int missing = ENOENT;
    for (;;) {
        size_t n = strcspn(dirs, ":");
        if (n >= PATH_MAX || snprintf(path, PATH_MAX, "%.*s%s%s",
            (int)n, dirs, n ? "/" : "", cc) >= PATH_MAX) return fail(ENAMETOOLONG);
        struct stat st;
        if (stat(path, &st) == 0) {
            if (S_ISREG(st.st_mode) && access(path, X_OK) == 0) return 0;
            missing = EACCES;
        } else if (errno == EACCES) missing = EACCES;
        else if (errno != ENOENT && errno != ENOTDIR) return -1;
        if (!dirs[n]) return fail(missing);
        dirs += n + 1;
    }
}

/* Bind the selected executable's location and contents, including wrappers
 * that preserve --version across edits. No mtime/size-only fast path. */
static int fingerprint(const char *path, char hex[65]) {
    char resolved[PATH_MAX];
    if (!realpath(path, resolved)) return -1;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return -1;
    Sha256 s = initial;
    update(&s, path, strlen(path) + 1);
    update(&s, resolved, strlen(resolved) + 1);
    char buf[16384];
    struct stat before, after;
    int err = 0;
    if (fstat(fd, &before) < 0) err = errno;
    else if (!S_ISREG(before.st_mode) || before.st_size <= 0) err = ENOEXEC;
    off_t total = 0;
    while (!err) {
        ssize_t n = read(fd, buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) err = errno;
        if (n <= 0) break;
        if (n > before.st_size - total) err = EAGAIN;
        else if (!update(&s, buf, (size_t)n)) err = EOVERFLOW;
        else total += n;
    }
    if (!err && stat(path, &after) < 0) err = errno;
    if (!err && (before.st_dev != after.st_dev || before.st_ino != after.st_ino ||
                 before.st_size != total || after.st_size != total ||
                 before.st_mtime != after.st_mtime || before.st_ctime != after.st_ctime))
        err = EAGAIN;
    close(fd);
    if (err) return fail(err);
    finish(&s, hex);
    return 0;
}

/* Drain both pipes concurrently. The extra byte distinguishes an exact
 * limit from a truncated version. The deadline covers closed pipes too. */
static int collect(pid_t *pid, struct pollfd pipes[2], unsigned char *record) {
    unsigned char bytes[2][RDC_TOOLCHAIN_LIMIT + 1];
    size_t used[2] = {0};
    struct timespec start, now;
    if (clock_gettime(CLOCK_MONOTONIC, &start) < 0) return -1;
    for (;;) {
        if (clock_gettime(CLOCK_MONOTONIC, &now) < 0) return -1;
        if (now.tv_sec - start.tv_sec >= 10) return fail(ETIMEDOUT);
        bool closed = pipes[0].fd < 0 && pipes[1].fd < 0;
        if (closed) {
            int status;
            pid_t done = waitpid(*pid, &status, WNOHANG);
            if (done < 0 && errno != EINTR) {
                if (errno == ECHILD) *pid = 0;
                return -1;
            }
            if (done == *pid) {
                *pid = 0;
                if (!WIFEXITED(status) || WEXITSTATUS(status) || !(used[0] + used[1]))
                    return fail(ENOEXEC);
                break;
            }
        }
        if (poll(pipes, 2, closed ? 5 : 100) < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        for (int i = 0; i < 2; ++i) {
            if (!pipes[i].revents) continue;
            ssize_t n = read(pipes[i].fd, bytes[i] + used[i], sizeof bytes[i] - used[i]);
            if (n < 0 && errno == EINTR) continue;
            if (n < 0) return -1;
            if (!n) {
                close(pipes[i].fd);
                pipes[i].fd = -1;
            }
            used[i] += (size_t)n;
            if (used[i] > RDC_TOOLCHAIN_LIMIT) return fail(E2BIG);
        }
    }
    for (int i = 0; i < 2; ++i) {
        record[LENGTHS + 2 * i] = (unsigned char)(used[i] >> 8);
        record[LENGTHS + 2 * i + 1] = (unsigned char)used[i];
        memcpy(record + DATA + (i ? used[0] : 0), bytes[i], used[i]);
    }
    return (int)(DATA + used[0] + used[1]);
}

static int version(const char *cc, const char *path, unsigned char *record) {
    int out[2], err[2];
    if (pipe(out) < 0) return -1;
    if (pipe(err) < 0) {
        int error = errno;
        close(out[0]); close(out[1]);
        return fail(error);
    }
    pid_t pid = fork();
    if (pid == 0) {
        close(out[0]); close(err[0]);
        if (dup2(out[1], 1) < 0 || dup2(err[1], 2) < 0) _exit(127);
        if (out[1] > 2) close(out[1]);
        if (err[1] > 2) close(err[1]);
        close(0);
        if (open("/dev/null", O_RDONLY) != 0) _exit(127);
        char *argv[] = {(char *)cc, "--version", NULL};
        execv(path, argv);
        _exit(127);
    }
    int error = errno;
    close(out[1]); close(err[1]);
    struct pollfd pipes[] = {{out[0], POLLIN, 0}, {err[0], POLLIN, 0}};
    int n = -1;
    if (pid > 0) {
        n = collect(&pid, pipes, record);
        error = errno;
        if (pid > 0) {
            kill(pid, SIGKILL);
            while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {}
        }
    }
    for (int i = 0; i < 2; ++i) if (pipes[i].fd >= 0) close(pipes[i].fd);
    return n < 0 ? fail(error) : n;
}

int rdc_toolchain_probe(unsigned char record[RDC_TOOLCHAIN_MAX], size_t *len) {
    if (!len) return fail(EINVAL);
    *len = 0;
    if (!record) return fail(EINVAL);
    char path[PATH_MAX], hash[65], after[65];
    const char *cc = compiler();
    if (resolve(cc, path) < 0 || fingerprint(path, hash) < 0) return -1;
    int n = version(cc, path, record);
    if (n < 0) return -1;
    if (resolve(cc, path) < 0 || fingerprint(path, after) < 0) return -1;
    if (strcmp(hash, after)) return fail(EAGAIN);
    memcpy(record, "tc01", 4);
    memcpy(record + FINGERPRINT, hash, 64);
    digest(cc, strlen(cc), hash);
    memcpy(record + CC_ID, hash, 64);
    digest(record, (size_t)n, hash);
    memcpy(record + n, hash, 64);
    *len = (size_t)n + 64;
    return 0;
}

RdcToolchainStatus rdc_toolchain_restore(const unsigned char *record, size_t len,
                                         RdcCacheBuild *build, char scope[65]) {
    if (!build || !scope) {
        errno = EINVAL;
        return RDC_TC_ERROR;
    }
    scope[0] = 0;
    build->cc = build->cc_stdout = build->cc_stderr = (RdcCacheBytes){0};
    if (!record || len < DATA + 64 || len > RDC_TOOLCHAIN_MAX || memcmp(record, "tc01", 4))
        return RDC_TC_INVALID;
    size_t a = 256u * record[LENGTHS] + record[LENGTHS + 1];
    size_t b = 256u * record[LENGTHS + 2] + record[LENGTHS + 3];
    if (a > RDC_TOOLCHAIN_LIMIT || b > RDC_TOOLCHAIN_LIMIT || a + b == 0 ||
        DATA + a + b + 64 != len) return RDC_TC_INVALID;
    char hash[65], path[PATH_MAX];
    digest(record, len - 64, hash);
    if (memcmp(record + len - 64, hash, 64)) return RDC_TC_INVALID;
    const char *cc = compiler();
    digest(cc, strlen(cc), hash);
    if (memcmp(record + CC_ID, hash, 64)) return RDC_TC_CHANGED;
    RdcToolchainStatus status = RDC_TC_CURRENT;
    if (resolve(cc, path) < 0) {
        if (errno != ENOENT) return RDC_TC_ERROR;
        status = RDC_TC_OFFLINE;
    } else {
        if (fingerprint(path, hash) < 0) return RDC_TC_ERROR;
        if (memcmp(record + FINGERPRINT, hash, 64)) return RDC_TC_CHANGED;
    }
    memcpy(hash, record + FINGERPRINT, 64);
    hash[64] = 0;
    if (strspn(hash, "0123456789abcdef") != 64) return RDC_TC_INVALID;
    memcpy(scope, hash, 65);
    build->cc = (RdcCacheBytes){cc, strlen(cc)};
    build->cc_stdout = (RdcCacheBytes){record + DATA, a};
    build->cc_stderr = (RdcCacheBytes){record + DATA + a, b};
    return status;
}
