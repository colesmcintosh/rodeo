#define _XOPEN_SOURCE 700
#include "../cached_driver.h"

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define BYTES(s) {s, sizeof(s) - 1}

#ifndef RDC_CACHED_DRIVER_ROUNDS
#define RDC_CACHED_DRIVER_ROUNDS 1
#endif

#ifdef RDC_CACHED_DRIVER_TRACE
/* Per-child history separates a normal hint miss from a subsequent error.
 * No logging or allocation while the competing callers are running. */
enum { HISTORY = 32 };
static struct event {
    const char *caller, *op;
    int line, error;
} events[HISTORY];
static size_t count;
static int missing_lock;

int rdc_trace_int(const char *caller, int line, const char *op, int result) {
    int saved = errno;
    if (result < 0 && saved == ENOENT && !strcmp(caller, "lock_key") && !strcmp(op, "openat"))
        missing_lock = 1;
    events[count++ % HISTORY] = (struct event){caller, op, line, result < 0 ? saved : 0};
    errno = saved;
    return result;
}

void *rdc_trace_ptr(const char *caller, int line, const char *op, void *result) {
    rdc_trace_int(caller, line, op, result ? 0 : -1);
    return result;
}

static void trace_failure(size_t child) {
    for (size_t n = count > HISTORY ? count - HISTORY : 0; n < count; ++n) {
        const struct event *e = &events[n % HISTORY];
        fprintf(stderr, "child %zu op %zu: %s:%d %s errno=%d\n",
                child, n, e->caller, e->line, e->op, e->error);
    }
}
#endif

static const char program[] =
    "#include \"rodeo_rt.h\"\n#include <signal.h>\n"
    "RdVal rd_fn_main(void) { rd_print(rd_str_static(\"hello\", 5)); return rd_ok(rd_void()); }\n"
    "int main(int n, char **v) { rd_init(n, v);\n"
    "  if (n > 1 && !strcmp(v[1], \"fail\")) return rd_main_status(rd_err(rd_error(rd_str_static(\"bad\", 3))));\n"
    "  if (n > 1 && !strcmp(v[1], \"signal\")) raise(SIGTERM);\n"
    "  if (n > 1 && !strcmp(v[1], \"two words ; false\")) return 23;\n"
    "  return rd_main_status(rd_fn_main()); }\n";

/* Run this binary as CC. Record real compile/link activity, including
 * probes, so a successful run cannot mask a silent rebuild. */
static int compiler(char **argv) {
    char event = !strcmp(argv[1], "--version") ? 'V' :
                 !strcmp(argv[1], "-fsyntax-only") ? 'H' :
                 !strcmp(argv[3], "-c") ? 'R' : 'L';
    int fd = open("calls", O_CREAT | O_WRONLY | O_APPEND, 0600);
    assert(fd >= 0 && write(fd, &event, 1) == 1 && close(fd) == 0);
    const char *fail = getenv("FAIL_STAGE");
    if (fail && *fail == event) return 42;
    if (fail && !strcmp(fail, "hide") && event == 'L')
        assert(rename("count cc", "hidden") == 0);
    if (event == 'V') return puts("test-cc 1") < 0;
    argv[0] = getenv("REAL_CC");
    execvp(argv[0], argv);
    return 127;
}

static void calls(const char *expected) {
    char buf[128];
    int fd = open("calls", O_RDONLY);
    if (fd < 0) {
        assert(errno == ENOENT && !*expected);
        return;
    }
    ssize_t n = read(fd, buf, sizeof buf);
    assert(n == (ssize_t)strlen(expected) && !memcmp(buf, expected, (size_t)n));
    assert(close(fd) == 0 && unlink("calls") == 0);
}

static RdcCacheBytes load(const char *name) {
    FILE *file = fopen(name, "rb");
    assert(file && fseek(file, 0, SEEK_END) == 0);
    long len = ftell(file);
    assert(len > 0);
    rewind(file);
    char *data = malloc((size_t)len);
    assert(data && fread(data, 1, (size_t)len, file) == (size_t)len && fclose(file) == 0);
    return (RdcCacheBytes){data, (size_t)len};
}

static void run(int fd, char *arg, int code, const char *expected) {
    FILE *out = tmpfile();
    int saved = dup(1), saved_err = dup(2);
    assert(out && saved >= 0 && saved_err >= 0);
    assert(dup2(fileno(out), 1) == 1 && dup2(fileno(out), 2) == 2);
    RdcDriverResult r = rdc_run_cached(fd, (char *[]){"a.out", arg, NULL});
    assert(dup2(saved, 1) == 1 && dup2(saved_err, 2) == 2);
    close(saved);
    close(saved_err);
    assert(r.status == (code ? RDC_DRIVER_RUN : RDC_DRIVER_OK) && r.detail == code);
    rewind(out);
    char buf[64];
    assert(fread(buf, 1, sizeof buf, out) == strlen(expected));
    assert(!memcmp(buf, expected, strlen(expected)) && fclose(out) == 0);
}

static int compile(int root, const RdcCachedInput *in, const char *events) {
    int fd;
    assert(rdc_compile_cached(root, in, NULL, &fd).status == RDC_DRIVER_OK && fd >= 0);
    calls(events);
    return fd;
}

static void concurrent(int root, const RdcCachedInput *in) {
    pid_t children[8];
    int gate[2];
    assert(pipe(gate) == 0);
    for (size_t i = 0; i < 8; ++i) {
        children[i] = fork();
        assert(children[i] >= 0);
        if (!children[i]) {
            close(gate[1]);
            char c;
            assert(read(gate[0], &c, 1) == 0);
            int fd;
#ifdef RDC_CACHED_DRIVER_TRACE
            count = 0;
            missing_lock = 0;
#endif
            RdcDriverResult result = rdc_compile_cached(root, in, NULL, &fd);
            if (result.status != RDC_DRIVER_OK) {
                const char *stage = "unknown";
                switch (result.status) {
                    case RDC_DRIVER_IO: stage = "I/O"; break;
                    case RDC_DRIVER_INVOKE: stage = "invoke"; break;
                    case RDC_DRIVER_CURL: stage = "curl probe"; break;
                    case RDC_DRIVER_RUNTIME: stage = "runtime"; break;
                    case RDC_DRIVER_LINK: stage = "link"; break;
                    default: break;
                }
                int sys = result.status == RDC_DRIVER_IO || result.status == RDC_DRIVER_INVOKE;
                fprintf(stderr, "concurrent child %zu: %s failed, %s=%d (%s)\n", i, stage,
                        sys ? "errno" : "detail", result.detail,
                        sys ? strerror(result.detail) : "exit code or negative signal");
#ifdef RDC_CACHED_DRIVER_TRACE
                trace_failure(i);
#endif
            }
            assert(result.status == RDC_DRIVER_OK);
#ifdef RDC_CACHED_DRIVER_TRACE
            if (missing_lock)
                fprintf(stderr, "concurrent child %zu: acquired existing lock after ENOENT\n", i);
#endif
            run(fd, NULL, 0, "hello\n");
            _exit(0);
        }
    }
    close(gate[0]);
    close(gate[1]);
    for (size_t i = 0; i < 8; ++i) {
        int status;
        assert(waitpid(children[i], &status, 0) == children[i]);
        assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    }
    FILE *log = fopen("calls", "r");
    assert(log);
    int runtimes = 0, links = 0, c;
    while ((c = fgetc(log)) != EOF) {
        if (c == 'R') ++runtimes;
        else if (c == 'L') ++links;
        else assert(c == 'V');
    }
    assert(runtimes == 1 && links == 1 && fclose(log) == 0 && unlink("calls") == 0);
}

static char binary[PATH_MAX], object[PATH_MAX], hint[PATH_MAX];

static int locate(const char *path, const struct stat *st, int type, struct FTW *info) {
    (void)st;
    if (type != FTW_F) return 0;
    const char *name = path + info->base;
    char *dest = !strcmp(name, "a.out") ? binary :
                 !strcmp(name, "rodeo_rt.o") ? object : strstr(name, ".hint") ? hint : NULL;
    if (dest) {
        assert(!*dest && strlen(path) < PATH_MAX);
        strcpy(dest, path);
    }
    return 0;
}

static int cleanup(const char *path, const struct stat *st, int type, struct FTW *info) {
    (void)st; (void)type; (void)info;
    return remove(path);
}

int main(int argc, char **argv) {
    if (argc > 1) return compiler(argv);
    char cwd[PATH_MAX], tmp[PATH_MAX];
    char *self = realpath(argv[0], NULL);
    assert(self && getcwd(cwd, sizeof cwd));
    if (access("crates/rodeo/runtime", F_OK)) assert(chdir("..") == 0);
    RdcCachedInput in = {
        .emitted_c = program, .source = BYTES("hello"), .version = BYTES("0.1.0"),
        .runtime_c = load("crates/rodeo/runtime/rodeo_rt.c"),
        .runtime_h = load("crates/rodeo/runtime/rodeo_rt.h")
    };
    assert(chdir(cwd) == 0);
    const char *temp = getenv("TMPDIR");
    int n = snprintf(tmp, sizeof tmp, "%s/rdc-native-XXXXXX", temp && *temp ? temp : "/tmp");
    assert(n > 0 && n < PATH_MAX && mkdtemp(tmp) && chdir(tmp) == 0);
    assert(symlink(self, "count cc") == 0 && symlink(self, "other cc") == 0);
    free(self);
    const char *cc = getenv("CC");
    assert(setenv("REAL_CC", cc ? cc : "cc", 1) == 0);
    assert(setenv("CC", "./count cc", 1) == 0);
    int root = rdc_cache_open_at(AT_FDCWD, "cache");
    assert(root >= 0);
    for (int round = 1; ; ++round) {
        fprintf(stderr, "cached driver: concurrent cold build %d/%d\n",
                round, RDC_CACHED_DRIVER_ROUNDS);
        concurrent(root, &in);
        if (round >= RDC_CACHED_DRIVER_ROUNDS) break;
        assert(close(root) == 0);
        assert(nftw("cache", cleanup, 8, FTW_DEPTH | FTW_PHYS) == 0);
        root = rdc_cache_open_at(AT_FDCWD, "cache");
        assert(root >= 0);
    }
    int fd = compile(root, &in, "");
    run(fd, "two words ; false", 23, "");
    run(fd, "fail", 1, "error: bad\n");
    run(fd, "signal", -SIGTERM, "");
    close(fd);

    assert(nftw("cache", locate, 8, FTW_PHYS) == 0 && *hint && *object && *binary);
    assert(rename("count cc", "hidden") == 0);
    fd = compile(root, &in, "");
    run(fd, NULL, 0, "hello\n");
    close(fd);
    assert(rdc_compile_cached(root, &in, "explicit", &fd).status == RDC_DRIVER_INVOKE && fd == -1);
    assert(truncate(binary, 7) == 0);
    assert(rdc_compile_cached(root, &in, NULL, &fd).status == RDC_DRIVER_INVOKE && fd == -1);
    assert(rename("hidden", "count cc") == 0);
    close(compile(root, &in, "VL"));
    assert(truncate(hint, 10) == 0);
    assert(rename("count cc", "hidden") == 0);
    assert(rdc_compile_cached(root, &in, NULL, &fd).status == RDC_DRIVER_INVOKE && fd == -1);
    assert(rename("hidden", "count cc") == 0);
    close(compile(root, &in, "V"));
    assert(rename(hint, "saved") == 0 && symlink("saved", hint) == 0);
    assert(rdc_compile_cached(root, &in, NULL, &fd).status == RDC_DRIVER_IO && fd == -1);
    calls("");
    assert(unlink(hint) == 0 && rename("saved", hint) == 0);

    assert(rdc_compile_cached(root, &in, "explicit", &fd).status == RDC_DRIVER_OK && fd == -1);
    calls("VL");
    assert(setenv("FAIL_STAGE", "L", 1) == 0);
    RdcDriverResult r = rdc_compile_cached(root, &in, "explicit", &fd);
    assert(r.status == RDC_DRIVER_LINK && r.detail == 42 && fd == -1);
    calls("VL");
    /* A toolchain that disappears during a successful compiler call must
     * not advance the cache or replace the previous executable. */
    assert(setenv("FAIL_STAGE", "hide", 1) == 0);
    RdcCachedInput different = in;
    different.emitted_c = "int main(void) { return 77; }";
    r = rdc_compile_cached(root, &different, "explicit", &fd);
    assert(r.status == RDC_DRIVER_IO && r.detail == ENOENT && fd == -1);
    calls("VL");
    assert(rename("hidden", "count cc") == 0);
    assert(unsetenv("FAIL_STAGE") == 0);
    fd = open("explicit", O_RDONLY);
    run(fd, NULL, 0, "hello\n");
    close(fd);

    assert(rdc_compile_cached(root, &different, "explicit", &fd).status == RDC_DRIVER_OK);
    calls("VL");
    assert(rename("count cc", "hidden") == 0);
    assert(rdc_compile_cached(root, &different, NULL, &fd).status == RDC_DRIVER_INVOKE && fd == -1);
    assert(rename("hidden", "count cc") == 0);

    in.source = (RdcCacheBytes)BYTES("changed source");
    close(compile(root, &in, "VL"));
    in.extra = (RdcCacheBytes)BYTES("snap\0shot");
    close(compile(root, &in, "VL"));
    in.emitted_c = "int main(void) { return 19; }";
    fd = compile(root, &in, "VL");
    run(fd, NULL, 19, "");
    close(fd);
    assert(truncate(object, 5) == 0);
    close(compile(root, &in, ""));
    in.extra = (RdcCacheBytes){0};
    close(compile(root, &in, "VRL"));
    assert(setenv("CC", "./other cc", 1) == 0);
    close(compile(root, &in, "VRL"));
    in.version = (RdcCacheBytes)BYTES("0.1.1");
    assert(setenv("FAIL_STAGE", "R", 1) == 0);
    r = rdc_compile_cached(root, &in, NULL, &fd);
    assert(r.status == RDC_DRIVER_RUNTIME && r.detail == 42 && fd == -1);
    calls("VR");
    assert(unsetenv("FAIL_STAGE") == 0);
    close(compile(root, &in, "VRL"));
    /* A changed header or runtime body must miss the object independently.
     * Stop at the compiler to prove the stage without publishing bad C. */
    RdcCachedInput changed = in;
    assert(setenv("FAIL_STAGE", "R", 1) == 0);
    changed.runtime_c.len--;
    assert(rdc_compile_cached(root, &changed, NULL, &fd).status == RDC_DRIVER_RUNTIME);
    calls("VR");
    changed = in;
    changed.runtime_h.len--;
    assert(rdc_compile_cached(root, &changed, NULL, &fd).status == RDC_DRIVER_RUNTIME);
    calls("VR");
    assert(unsetenv("FAIL_STAGE") == 0);

    /* Version probing is best effort, but unidentified builds must never
     * enter the cache or produce an offline hit. */
    changed = in;
    changed.extra = (RdcCacheBytes)BYTES("unidentified");
    assert(setenv("FAIL_STAGE", "V", 1) == 0);
    fd = compile(root, &changed, "VRL");
    run(fd, NULL, 19, "");
    close(fd);
    assert(unsetenv("FAIL_STAGE") == 0);
    assert(rename("other cc", "hidden") == 0);
    assert(rdc_compile_cached(root, &changed, NULL, &fd).status == RDC_DRIVER_INVOKE && fd == -1);
    assert(rename("hidden", "other cc") == 0);

    in.emitted_c = "#include \"rodeo_rt.h\"\nRdVal (*get)(RdVal) = rd_http_get;\n"
                   "int main(void) {return !get;}\n";
    assert(setenv("FAIL_STAGE", "H", 1) == 0);
    r = rdc_compile_cached(root, &in, NULL, &fd);
    assert(r.status == RDC_DRIVER_CURL && r.detail == 42 && fd == -1);
    calls("VH");
    assert(unsetenv("FAIL_STAGE") == 0);
    if (getenv("RDC_TEST_HTTP")) {
        close(compile(root, &in, "VHRL"));
        close(compile(root, &in, ""));
    }
    free((void *)in.runtime_c.data);
    free((void *)in.runtime_h.data);
    assert(close(root) == 0 && chdir(cwd) == 0);
    assert(nftw(tmp, cleanup, 8, FTW_DEPTH | FTW_PHYS) == 0);
}
