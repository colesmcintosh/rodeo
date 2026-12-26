#include "../cli.h"

#include <assert.h>
#include <stdint.h>
#include <string.h>

#define PARSE(...) parse((const char *[]){__VA_ARGS__, NULL})

static RdcCli parse(const char **args) {
    size_t n = 0;
    while (args[n]) ++n;
    RdcCli result;
    assert(rdc_cli_parse(n, args, "0.1.0", &result));
    assert((result.status == -1) == (result.message == NULL));
    return result;
}

static void message(RdcCli c, int status, const char *expected) {
    assert(c.status == status && c.message && !strcmp(c.message, expected));
    assert(!c.path && !c.output && !c.argv);
    rdc_cli_free(&c);
    assert(!c.storage);
}

static void commands(void) {
    static const struct { const char *name, *alias; RdcCliAction action; } cases[] = {
        {"ride", "run", RDC_CLI_RIDE}, {"brand", "build", RDC_CLI_BRAND},
        {"wrangle", "fmt", RDC_CLI_WRANGLE}, {"rope", "check", RDC_CLI_ROPE},
        {"corral", "pkg", RDC_CLI_CORRAL}, {"saddle", "repl", RDC_CLI_SADDLE}
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        const char *names[] = {cases[i].name, cases[i].alias};
        for (size_t j = 0; j < 2; ++j) {
            RdcCli c = PARSE(names[j], "script.rodeo");
            assert(c.action == cases[i].action);
            assert(c.status == (c.action == RDC_CLI_CORRAL ? 0 : -1));
            rdc_cli_free(&c);
            c = PARSE(names[j], j ? "-h" : "--help");
            assert(c.action == RDC_CLI_HELP && c.status == 0 && strstr(c.message, cases[i].name));
            rdc_cli_free(&c);
        }
    }
    RdcCli c;
    assert(rdc_cli_parse(0, NULL, "custom", &c));
    assert(c.action == RDC_CLI_HELP && c.status == 0 && strstr(c.message, "Rodeo custom —"));
    rdc_cli_free(&c);
    assert(!rdc_cli_parse(SIZE_MAX, NULL, "", &c) && !c.storage);
    rdc_cli_free(&c);
    message(PARSE("--version", "ignored"), 0, "rodeo 0.1.0\n");
    message(PARSE("-V"), 0, "rodeo 0.1.0\n");
    message(PARSE("version"), 0, "rodeo 0.1.0\n");
    message(PARSE("pkg", "add", "foo"), 0,
            "rodeo corral: package manager is a stub in v0\n"
            "fix: Rodeo v0 programs use the built-in standard library; no packages are required\n");
}

static void options(void) {
    RdcCli c = PARSE("ride", "script", "--", "--", "--help", "", "two words", "--json");
    assert(!strcmp(c.path, "script") && !c.json && c.argc == 5 && !c.argv[5]);
    assert(!strcmp(c.argv[0], "--") && !strcmp(c.argv[1], "--help") && !*c.argv[2]);
    assert(!strcmp(c.argv[3], "two words") && !strcmp(c.argv[4], "--json"));
    rdc_cli_free(&c);
    c = PARSE("run", "file", "-h", "--", "\xe2\x82!", "\xff", "🐎");
    assert(c.argc == 5 && !strcmp(c.argv[0], "-h") && !strcmp(c.argv[1], "--"));
    assert(!strcmp(c.argv[2], "�!") && !strcmp(c.argv[3], "�") && !strcmp(c.argv[4], "🐎"));
    rdc_cli_free(&c);
    c = PARSE("check", "--ignore", "f", "other", "--json");
    assert(c.json && !strcmp(c.path, "f"));
    rdc_cli_free(&c);
    c = PARSE("fmt", "--json", "f", "g");
    assert(!c.json && !strcmp(c.path, "f"));
    rdc_cli_free(&c);
    c = PARSE("repl", "ignored", "--json");
    assert(c.json && !c.path);
    rdc_cli_free(&c);
    c = PARSE("build", "-o", "first", "--foo", "f", "ignored", "-o", "-last");
    assert(!strcmp(c.path, "f") && !strcmp(c.output, "-last"));
    rdc_cli_free(&c);
    const char *paths[][2] = {
        {"dir/script.rodeo", "script"}, {".hidden", ".hidden"}, {"a.b.c", "a.b"},
        {"a./.", "a"}, {"dir/../", "a.out"}, {"/", "a.out"}, {"", "a.out"}
    };
    for (size_t i = 0; i < sizeof paths / sizeof paths[0]; ++i) {
        c = PARSE("brand", paths[i][0]);
        assert(!strcmp(c.output, paths[i][1]));
        rdc_cli_free(&c);
    }
    message(PARSE("brand", "-o", "--help"), 0,
            "rodeo brand (build) — compile a .rodeo file to a native binary\n"
            "usage: rodeo brand file.rodeo [-o path]\n");
}

int main(void) {
    commands();
    options();
    message(PARSE("run", "--", "f"), 2, "error: `rodeo ride` needs a .rodeo file\nfix: rodeo ride script.rodeo\n");
    message(PARSE("build", "-o", "p"), 2, "error: `rodeo brand` needs a .rodeo file\nfix: rodeo brand script.rodeo -o script\n");
    message(PARSE("brand", "f", "-o"), 2, "error: `-o` needs a path\nfix: rodeo brand file.rodeo -o out\n");
    message(PARSE("rope", "--json"), 2, "error: `rodeo rope` needs a .rodeo file\nfix: rodeo rope script.rodeo\n");
    message(PARSE("fmt"), 2, "error: `rodeo wrangle` needs a .rodeo file\nfix: rodeo wrangle script.rodeo\n");
    message(PARSE("gallop"), 2, "error: unknown command `gallop`\nfix: run `rodeo help` and use ride, "
            "brand, wrangle, rope, saddle, or corral (or the aliases run, build, fmt, check, repl, pkg)\n");
}
