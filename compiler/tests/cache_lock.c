#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define KEY "c1-bin-cadd9de0568bb10a1ff588555b32766ae268d0594c6d29ab0f76a9680e978c1c"
#define LOCK KEY ".lock"

/* Model the failed create-open from the macOS cold build. All subsequent
 * filesystem and locking operations are real. */
static int create_error, calls;

static int lock_open(int root, const char *path, int flags, ...) {
    assert(!strcmp(path, LOCK));
    const int expected = O_RDWR | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK;
    if (++calls == 1) {
        assert(flags == (expected | O_CREAT));
        errno = create_error;
        return -1;
    }
    assert(calls == 2 && flags == expected);
    return openat(root, path, flags);
}

#define openat(...) lock_open(__VA_ARGS__)
#include "../cache.c"
#undef openat

static int acquire(int root, int error) {
    const RdcCacheKey key = {KEY};
    create_error = error;
    calls = 0;
    int fd = rdc_build_lock(root, &key);
    if (error != ENOENT) assert(calls == 1);
    return fd;
}

int main(void) {
    int root = open(".", O_RDONLY | O_DIRECTORY);
    assert(root >= 0);
    assert(acquire(root, ENOENT) == -1 && errno == ENOENT);
    assert(access(LOCK, F_OK) < 0 && errno == ENOENT);

    /* A peer has already created the stable lock. Verify the exact inode
     * and that another process actually encounters the write lock. */
    int peer = open(LOCK, O_RDWR | O_CREAT | O_EXCL, 0600);
    assert(peer >= 0);
    assert(acquire(root, EACCES) == -1 && errno == EACCES);
    int fd = acquire(root, ENOENT);
    struct stat a, b;
    assert(fd >= 0);
    assert(calls == 2 && fstat(fd, &a) == 0 && fstat(peer, &b) == 0);
    assert(a.st_dev == b.st_dev && a.st_ino == b.st_ino);
    pid_t pid = fork();
    assert(pid >= 0);
    if (!pid) {
        struct flock lock = {.l_type = F_WRLCK, .l_whence = SEEK_SET};
        assert(fcntl(peer, F_SETLK, &lock) == -1 && (errno == EACCES || errno == EAGAIN));
        _exit(0);
    }
    int status;
    assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    assert(close(fd) == 0 && close(peer) == 0);

    assert(chmod(LOCK, 0644) == 0);
    assert(acquire(root, ENOENT) == -1 && errno == EPERM);
    assert(chmod(LOCK, 0600) == 0 && link(LOCK, "other") == 0);
    assert(acquire(root, ENOENT) == -1 && errno == EPERM);
    assert(unlink(LOCK) == 0 && symlink("other", LOCK) == 0);
    assert(acquire(root, ENOENT) == -1);
    assert(unlink(LOCK) == 0 && unlink("other") == 0 && close(root) == 0);
}
