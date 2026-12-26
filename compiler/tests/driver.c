/* Run from the repository root or compiler/. Set RDC_TEST_HTTP=1 to also
 * link with the host's libcurl development files. No network is needed. */
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE 1 /* Expose mkdtemp alongside the POSIX declarations. */
#endif
#define _XOPEN_SOURCE 700
#include "../driver.h"

#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

/* C equivalent of examples/hello.rodeo, including the generated entry point. */
static const char hello[] =
    "#include \"rodeo_rt.h\"\n\n"
    "RdVal rd_fn_main(void);\n\n"
    "RdVal rd_fn_main(void) {\n"
    "    (void)rd_print(rd_str_static(\"hello\", 5));\n"
    "    return rd_ok(rd_void());\n"
    "}\n\n"
    "int main(int argc, char **argv) {\n"
    "    rd_init(argc, argv);\n"
    "    return rd_main_status(rd_fn_main());\n"
    "}\n";

static const char http[] =
    "#include \"rodeo_rt.h\"\n"
    "RdVal (*get)(RdVal) = rd_http_get;\n"
    "int main(void) { return !get; }\n";

static void run_hello(const char *path) {
    FILE *out = tmpfile();
    assert(out);
    pid_t pid = fork();
    assert(pid >= 0);
    if (!pid) {
        if (dup2(fileno(out), STDOUT_FILENO) >= 0) execl(path, path, (char *)NULL);
        _exit(127);
    }
    int status;
    assert(waitpid(pid, &status, 0) == pid);
    assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    rewind(out);
    char buf[16];
    assert(fread(buf, 1, sizeof buf, out) == 6 && !memcmp(buf, "hello\n", 6));
    assert(fclose(out) == 0);
}

/* Re-exec this test as CC to exercise failures without requiring a broken
 * toolchain or a machine without curl headers. */
static int fake_cc(int argc, char **argv) {
    int curl = !strcmp(argv[0], "./http compiler");
    if (!strcmp(argv[1], "-fsyntax-only")) {
        assert(argc == 7 && !strcmp(argv[5], "curl/curl.h"));
        return curl ? 0 : 42;
    }
    assert(argc == 10 + curl && !strcmp(argv[1], "-O3") && !strcmp(argv[2], "-std=c11"));
    assert(!strcmp(argv[7], "-I") && !strcmp(argv[9], "-pthread"));
    if (!strcmp(argv[3], "-c")) {
        if (curl) assert(!strcmp(argv[10], "-DRD_WITH_CURL"));
        return strstr(argv[4], "broken") ? 23 : 0;
    }
    assert(!strcmp(argv[3], "-o"));
    if (curl) {
        assert(!strcmp(argv[10], "-lcurl"));
        return 17;
    }
    FILE *partial = fopen(argv[4], "w");
    assert(partial && fclose(partial) == 0);
    raise(SIGTERM);
    return 1;
}

int main(int argc, char **argv) {
    if (argc > 1) return fake_cc(argc, argv);

    char *self = realpath(argv[0], NULL);
    char *runtime = realpath("crates/rodeo/runtime", NULL);
    if (!runtime) runtime = realpath("../crates/rodeo/runtime", NULL);
    assert(self && runtime);
    const char *tmp = getenv("TMPDIR");
    char dir[PATH_MAX], cwd[PATH_MAX];
    assert(getcwd(cwd, sizeof cwd));
    int n = snprintf(dir, sizeof dir, "%s/rdc-test-XXXXXX", tmp && *tmp ? tmp : "/tmp");
    assert(n > 0 && n < PATH_MAX);
    assert(mkdtemp(dir) && chdir(dir) == 0);

    const char *rt = "@rt with spaces";
    const char *parent = "-work; touch injected; #";
    const char *output = "-work; touch injected; #/hello $(false)";
    const char *compiler = "./compiler $(false)";
    assert(symlink(runtime, rt) == 0 && symlink(self, compiler) == 0);
    assert(symlink(self, "./http compiler") == 0);
    free(runtime);
    free(self);
    assert(mkdir(parent, 0700) == 0);

    assert(rdc_compile_c(hello, rt, output).status == RDC_DRIVER_OK);
    run_hello(output);
    if (getenv("RDC_TEST_HTTP")) {
        assert(rdc_compile_c(http, rt, "http").status == RDC_DRIVER_OK);
        assert(unlink("http") == 0);
    }

    assert(setenv("CC", "./missing compiler", 1) == 0);
    RdcDriverResult result = rdc_compile_c(hello, rt, output);
    assert(result.status == RDC_DRIVER_INVOKE && result.detail == ENOENT);
    assert(setenv("CC", compiler, 1) == 0);
    result = rdc_compile_c(http, rt, output);
    assert(result.status == RDC_DRIVER_CURL && result.detail == 42);
    result = rdc_compile_c(hello, "broken", output);
    assert(result.status == RDC_DRIVER_RUNTIME && result.detail == 23);
    result = rdc_compile_c(hello, rt, output);
    assert(result.status == RDC_DRIVER_LINK && result.detail == -SIGTERM);
    assert(setenv("CC", "./http compiler", 1) == 0);
    result = rdc_compile_c(http, rt, output);
    assert(result.status == RDC_DRIVER_LINK && result.detail == 17);
    result = rdc_compile_c(hello, rt, "missing/output");
    assert(result.status == RDC_DRIVER_IO && result.detail == ENOENT);
    run_hello(output);

    /* Any unremoved staging files or shell side effects fail rmdir. */
    assert(unlink(output) == 0 && rmdir(parent) == 0);
    assert(unlink(compiler) == 0 && unlink("./http compiler") == 0 && unlink(rt) == 0);
    assert(chdir(cwd) == 0 && rmdir(dir) == 0);
}
