#include "dispatch.h"

#include <assert.h>
#include <stdint.h>
#include <string.h>

typedef struct {
    const char *called;
    bool json;
    int status;
} Record;

static int record(RdcCliIO io, const char *name) {
    Record *r = io.context;
    assert(!r->called);
    r->called = name;
    return r->status;
}

static int ride(RdcCliIO io, const char *path, size_t argc, char *const *argv) {
    assert(!strcmp(path, "my file.rodeo") && !argv[argc]);
    if (argc) {
        const char *expected[] = {"--", "", "--help", "a b", "--json", "�"};
        assert(argc == sizeof expected / sizeof *expected);
        for (size_t i = 0; i < argc; ++i) assert(!strcmp(argv[i], expected[i]));
    }
    return record(io, argc ? "ride args" : "ride");
}

static int brand(RdcCliIO io, const char *path, const char *output) {
    assert(!strcmp(path, "src/f.rodeo"));
    assert(!strcmp(output, "f") || !strcmp(output, "out file"));
    return record(io, !strcmp(output, "f") ? "default" : "explicit");
}

static int wrangle(RdcCliIO io, const char *path) {
    assert(!strcmp(path, "f"));
    return record(io, "wrangle");
}

static int rope(RdcCliIO io, const char *path, bool json) {
    assert(!strcmp(path, "f"));
    Record *r = io.context;
    r->json = json;
    return record(io, "rope");
}

static int saddle(RdcCliIO io, bool json) {
    Record *r = io.context;
    r->json = json;
    return record(io, "saddle");
}

#define RUN(...) run(io, &backends, (const char *[]){__VA_ARGS__, NULL})

static int run(RdcCliIO io, const RdcCliBackends *backends, const char **args) {
    Record *r = io.context;
    r->called = NULL;
    size_t n = 0;
    while (args[n]) ++n;
    return rdc_cli_run(n, args, "test", io, backends);
}

int main(void) {
    Record r = {.status = 213};
    RdcCliIO io = {tmpfile(), tmpfile(), &r};
    if (!io.out || !io.err) {
        if (io.out) fclose(io.out);
        if (io.err) fclose(io.err);
        return 1;
    }
    RdcCliBackends backends = {
        .ride = ride, .brand = brand, .wrangle = wrangle, .rope = rope, .saddle = saddle
    };
    assert(RUN("run", "my file.rodeo", "--", "--", "", "--help", "a b", "--json", "\xff") == 213);
    assert(!strcmp(r.called, "ride args"));
    assert(RUN("ride", "my file.rodeo") == 213 && !strcmp(r.called, "ride"));
    assert(RUN("brand", "src/f.rodeo") == 213 && !strcmp(r.called, "default"));
    assert(RUN("build", "-o", "old", "src/f.rodeo", "-o", "out file") == 213);
    assert(!strcmp(r.called, "explicit"));
    r.status = 0;
    assert(RUN("fmt", "f") == 0 && !strcmp(r.called, "wrangle"));
    assert(RUN("check", "f", "--json") == 0 && !strcmp(r.called, "rope") && r.json);
    assert(RUN("rope", "f") == 0 && !strcmp(r.called, "rope") && !r.json);
    assert(RUN("repl", "--json") == 0 && !strcmp(r.called, "saddle") && r.json);
    assert(RUN("saddle") == 0 && !strcmp(r.called, "saddle") && !r.json);
    assert(ftell(io.out) == 0 && ftell(io.err) == 0);

    r.status = 256;
    assert(RUN("wrangle", "f") == 1);
    backends.ride = NULL;
    assert(RUN("ride", "f") == RDC_CLI_UNAVAILABLE && !r.called);
    assert(RUN("brand", "f", "-o") == 2 && !r.called);
    assert(RUN("check", "f", "-h") == 0 && !r.called);
    assert(RUN("pkg") == 0 && !r.called);
    assert(RUN("-V") == 0 && !r.called);
    assert(rdc_cli_run(SIZE_MAX, NULL, "test", io, &backends) == 1 && !r.called);
    assert(ftell(io.out) > 0 && ftell(io.err) > 0);
    assert(!fclose(io.out));
    assert(!fclose(io.err));
}
