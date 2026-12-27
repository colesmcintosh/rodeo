#define _POSIX_C_SOURCE 200809L
#include "../cache.h"

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

/* c1 vectors from tests/cache_key.c */
#define BIN "c1-bin-cadd9de0568bb10a1ff588555b32766ae268d0594c6d29ab0f76a9680e978c1c"
#define OBJ "c1-obj-df6d54aaabf9fe55eaa018d7e1c669e3d6bb437086f464b7b8f90691511a8eae"
static const RdcCacheKey bin = {BIN}, obj = {OBJ};
static const char payload[] = "0123456789\0abcdef";

static int create(const char *path, mode_t mode) {
    int fd = open(path, O_CREAT | O_EXCL | O_RDWR, mode);
    assert(fd >= 0);
    assert(write(fd, payload, sizeof payload) == (ssize_t)sizeof payload);
    return fd;
}

static void verify(int fd, int executable) {
    struct stat st;
    char buf[sizeof payload + 1];
    assert(fd >= 0 && fstat(fd, &st) == 0);
    assert((st.st_mode & 07777) == (executable ? 0700 : 0600));
    assert(read(fd, buf, sizeof buf) == (ssize_t)sizeof payload);
    assert(!memcmp(buf, payload, sizeof payload));
    assert(close(fd) == 0);
}

static void miss(int root) {
    assert(rdc_cache_lookup(root, &bin) < 0 && errno == ENOENT);
}

static void remove_entry(void) {
    assert(unlink(BIN "/a.out") == 0);
    assert(unlink(BIN "/sha256") == 0);
    assert(rmdir(BIN) == 0);
}

static void corruption(int root, int source) {
    miss(root);
    verify(rdc_cache_publish(root, &bin, source), 1);
    verify(rdc_cache_lookup(root, &bin), 1);
    assert(lseek(source, 0, SEEK_CUR) == (off_t)sizeof payload);

    /* hashlib.sha256(BIN.encode() + payload), including the final NUL. */
    char stored[65];
    int meta = open(BIN "/sha256", O_RDONLY);
    assert(meta >= 0 && read(meta, stored, sizeof stored) == 64 && close(meta) == 0);
    assert(!memcmp(stored, "5de1775aafb2d42d3fa27246f194fcc55ee24dcddae10c9fb6b66208ffa0fef9", 64));

    int fd = open(BIN "/a.out", O_WRONLY);
    assert(fd >= 0 && write(fd, "X", 1) == 1 && close(fd) == 0);
    miss(root);
    verify(rdc_cache_publish(root, &bin, source), 1);
    assert(truncate(BIN "/a.out", 1) == 0);
    miss(root);
    verify(rdc_cache_publish(root, &bin, source), 1);
    assert(chmod(BIN "/a.out", 0600) == 0);
    miss(root);
    verify(rdc_cache_publish(root, &bin, source), 1);
    assert(truncate(BIN "/sha256", 63) == 0);
    miss(root);
    verify(rdc_cache_publish(root, &bin, source), 1);
    assert(truncate(BIN "/sha256", 65) == 0);
    miss(root);
    verify(rdc_cache_publish(root, &bin, source), 1);
    assert(unlink(BIN "/sha256") == 0);
    miss(root);
    verify(rdc_cache_publish(root, &bin, source), 1);

    /* Moving even an intact artifact and checksum to a different key fails. */
    assert(rename(BIN "/a.out", BIN "/rodeo_rt.o") == 0 && rename(BIN, OBJ) == 0);
    assert(rdc_cache_lookup(root, &obj) < 0 && errno == ENOENT);
    verify(rdc_cache_publish(root, &obj, source), 0);
    verify(rdc_cache_lookup(root, &obj), 0);
    assert(unlink(OBJ "/rodeo_rt.o") == 0 && unlink(OBJ "/sha256") == 0);
    assert(rmdir(OBJ) == 0 && unlink(OBJ ".lock") == 0);
}

static void unsafe(int root, int source) {
    RdcCacheKey bad = bin;
    bad.text[12] = '/';
    assert(rdc_cache_publish(root, &bad, source) < 0 && errno == EINVAL);
    bad = bin;
    bad.text[sizeof bad.text - 1] = 'a';
    assert(rdc_cache_lookup(root, &bad) < 0 && errno == EINVAL);
    assert(rdc_cache_open_at(root, "../escape") < 0 && errno == EINVAL);
    assert(fchmod(root, 0755) == 0);
    assert(rdc_cache_lookup(root, &bin) < 0 && errno == EPERM);
    assert(fchmod(root, 0700) == 0);
    assert(symlink(".", BIN) == 0);
    assert(rdc_cache_open_at(root, BIN) < 0 && rdc_cache_lookup(root, &bin) < 0);
    assert(rdc_cache_publish(root, &bin, source) < 0 && unlink(BIN) == 0);
    assert(unlink(BIN ".lock") == 0);
    const char *links[] = {BIN ".lock", BIN ".tmp", BIN "/sha256", BIN "/a.out"};
    for (size_t i = 0; i < 4; ++i) {
        if (i == 2) assert(mkdir(BIN, 0700) == 0);
        assert(symlink("source", links[i]) == 0);
        assert(rdc_cache_publish(root, &bin, source) < 0);
        assert(unlink(links[i]) == 0);
    }
    assert(link("source", BIN "/a.out") == 0);
    assert(rdc_cache_publish(root, &bin, source) < 0 && errno == EPERM);
    assert(unlink(BIN "/a.out") == 0);
    assert(mkfifo(BIN "/sha256", 0600) == 0);
    assert(rdc_cache_lookup(root, &bin) < 0 && errno == EPERM);
    assert(unlink(BIN "/sha256") == 0);
    verify(rdc_cache_publish(root, &bin, source), 1);
    assert(chmod(BIN "/a.out", 0722) == 0);
    assert(rdc_cache_lookup(root, &bin) < 0 && errno == EPERM);
    assert(rdc_cache_publish(root, &bin, source) < 0 && errno == EPERM);
    remove_entry();
}

static void interrupted(int sig) {
    (void)sig;
    _exit(23);
}

static void wait_child(pid_t pid, int code) {
    int status;
    assert(waitpid(pid, &status, 0) == pid);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == code);
}

static void failures(int root, int source) {
    /* Short writes to the artifact, then to the checksum. Finally exit
     * while holding the lock and leave a partial staging directory. */
    for (int i = 0; i < 3; ++i) {
        pid_t pid = fork();
        assert(pid >= 0);
        if (!pid) {
            struct rlimit lim;
            assert(getrlimit(RLIMIT_FSIZE, &lim) == 0);
            lim.rlim_cur = i ? 32 : 5;
            assert(signal(SIGXFSZ, i == 2 ? interrupted : SIG_IGN) != SIG_ERR);
            assert(setrlimit(RLIMIT_FSIZE, &lim) == 0);
            assert(rdc_cache_publish(root, &bin, source) == -1 && errno == EFBIG);
            _exit(0);
        }
        wait_child(pid, i == 2 ? 23 : 0);
        miss(root);
        assert((access(BIN ".tmp", F_OK) == 0) == (i == 2));
    }
}

static void concurrent(int root, int source) {
    pid_t children[32];
    int gate[2];
    assert(pipe(gate) == 0);
    for (size_t i = 0; i < 32; ++i) {
        children[i] = fork();
        assert(children[i] >= 0);
        if (!children[i]) {
            close(gate[1]);
            char c;
            assert(read(gate[0], &c, 1) == 0);
            verify(rdc_cache_publish(root, &bin, source), 1);
            verify(rdc_cache_lookup(root, &bin), 1);
            _exit(0);
        }
    }
    close(gate[0]);
    close(gate[1]);
    for (size_t i = 0; i < 32; ++i) wait_child(children[i], 0);
    assert(access(BIN ".tmp", F_OK) < 0 && errno == ENOENT);
    int other = create("other", 0700);
    assert(pwrite(other, "X", 1, 0) == 1);
    verify(rdc_cache_publish(root, &bin, other), 1);
    assert(close(other) == 0 && unlink("other") == 0);
    remove_entry();
}

int main(void) {
    const char *tmp = getenv("TMPDIR");
    char path[PATH_MAX], cwd[PATH_MAX];
    assert(getcwd(cwd, sizeof cwd));
    int n = snprintf(path, sizeof path, "%s/rdc-cache-XXXXXX", tmp && *tmp ? tmp : "/tmp");
    assert(n > 0 && n < PATH_MAX && mkdtemp(path) && chdir(path) == 0);
    int root = rdc_cache_open_at(AT_FDCWD, "cache");
    assert(root >= 0 && fchdir(root) == 0);
    int source = create("source", 0700);
    corruption(root, source);
    unsafe(root, source);
    failures(root, source);
    concurrent(root, source);
    assert(close(source) == 0 && close(root) == 0);
    assert(unlink("source") == 0 && unlink(BIN ".lock") == 0);
    assert(chdir("..") == 0 && rmdir("cache") == 0);
    assert(chdir(cwd) == 0 && rmdir(path) == 0);
}
