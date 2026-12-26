#include "cli.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static const char help[] =
    " — a natively compiled language for AI agents\n\n"
    "Usage:\n  rodeo <command> [args]\n\nCommands:\n"
    "  ride, run        compile and run a .rodeo file\n"
    "  brand, build     compile a .rodeo file to a native binary\n"
    "  wrangle, fmt     format a .rodeo file\n"
    "  rope, check      type-check a .rodeo file\n"
    "  corral, pkg      package manager (stub in v0)\n"
    "  saddle, repl     start an interactive session\n"
    "  help             show this help\n"
    "  version          print the compiler version\n"
    "\nExamples:\n"
    "  rodeo ride script.rodeo\n"
    "  rodeo rope --json script.rodeo\n"
    "  rodeo brand script.rodeo -o script\n";

static const char unknown_prefix[] = "error: unknown command `";
static const char unknown[] =
    "`\nfix: run `rodeo help` and use ride, brand, wrangle, rope, saddle, or corral "
    "(or the aliases run, build, fmt, check, repl, pkg)\n";

static const struct {
    const char *name, *alias;
    RdcCliAction action;
    const char *usage, *missing;
} commands[] = {
    {"ride", "run", RDC_CLI_RIDE,
     "rodeo ride (run) — compile and run a .rodeo file\nusage: rodeo ride file.rodeo [-- args...]\n",
     "error: `rodeo ride` needs a .rodeo file\nfix: rodeo ride script.rodeo\n"},
    {"brand", "build", RDC_CLI_BRAND,
     "rodeo brand (build) — compile a .rodeo file to a native binary\nusage: rodeo brand file.rodeo [-o path]\n",
     "error: `rodeo brand` needs a .rodeo file\nfix: rodeo brand script.rodeo -o script\n"},
    {"wrangle", "fmt", RDC_CLI_WRANGLE,
     "rodeo wrangle (fmt) — format a .rodeo file\nusage: rodeo wrangle file.rodeo\n",
     "error: `rodeo wrangle` needs a .rodeo file\nfix: rodeo wrangle script.rodeo\n"},
    {"rope", "check", RDC_CLI_ROPE,
     "rodeo rope (check) — type-check a .rodeo file\nusage: rodeo rope [--json] file.rodeo\n",
     "error: `rodeo rope` needs a .rodeo file\nfix: rodeo rope script.rodeo\n"},
    {"corral", "pkg", RDC_CLI_CORRAL,
     "rodeo corral (pkg) — package manager\nv0 is a stub: Rodeo programs use the standard library and need no packages.\n", NULL},
    {"saddle", "repl", RDC_CLI_SADDLE,
     "rodeo saddle (repl) — start an interactive session\nusage: rodeo saddle [--json]\n", NULL}
};

/* Match OsString::to_string_lossy. Replace the valid prefix of each
 * incomplete sequence once, leaving the offending next byte for later. */
static char *lossy(char *dst, const unsigned char *s) {
    while (*s) {
        unsigned c = *s;
        unsigned width = c < 128 ? 1 : c < 194 ? 0 : c < 224 ? 2 : c < 240 ? 3 : c < 245 ? 4 : 0;
        unsigned n = 1;
        while (n < width && s[n] >= 128 && s[n] <= 191) {
            if (n == 1 && ((c == 0xe0 && s[n] < 0xa0) || (c == 0xed && s[n] >= 0xa0) ||
                           (c == 0xf0 && s[n] < 0x90) || (c == 0xf4 && s[n] >= 0x90))) break;
            ++n;
        }
        if (n == width) {
            memcpy(dst, s, n);
            dst += n;
        } else {
            memcpy(dst, "\xef\xbf\xbd", 3);
            dst += 3;
        }
        s += n;
    }
    *dst++ = 0;
    return dst;
}

/* Unix Path::file_stem ignores trailing separators and dot components. */
static const char *stem(char *dst, const char *path) {
    const char *end = path + strlen(path);
    while (end > path) {
        while (end > path && end[-1] == '/') --end;
        const char *start = end;
        while (start > path && start[-1] != '/') --start;
        size_t len = (size_t)(end - start);
        if (len == 1 && *start == '.') {
            end = start;
            continue;
        }
        if (!len || (len == 2 && !memcmp(start, "..", 2))) break;
        for (size_t i = len; i > 1; --i) {
            if (start[i - 1] == '.') {
                len = i - 1;
                break;
            }
        }
        memcpy(dst, start, len);
        dst[len] = 0;
        return dst;
    }
    return "a.out";
}

static bool is_help(const char *s) {
    return !strcmp(s, "-h") || !strcmp(s, "--help");
}

static void reply(RdcCli *out, RdcCliAction action, const char *text) {
    *out = (RdcCli){.storage = out->storage, .action = action, .message = text,
                    .status = action == RDC_CLI_USAGE ? 2 : 0};
}

static void compose(char *dst, const char *prefix, const char *value, const char *suffix) {
    size_t a = strlen(prefix), b = strlen(value);
    memcpy(dst, prefix, a);
    memcpy(dst + a, value, b);
    memcpy(dst + a + b, suffix, strlen(suffix) + 1);
}

static void dispatch(char **args, const char *version, char *scratch, RdcCli *out) {
    const char *cmd = *args ? *args++ : "help";
    if (is_help(cmd) || !strcmp(cmd, "help")) {
        compose(scratch, "Rodeo ", version, help);
        reply(out, RDC_CLI_HELP, scratch);
        return;
    }
    if (!strcmp(cmd, "version") || !strcmp(cmd, "-V") || !strcmp(cmd, "--version")) {
        compose(scratch, "rodeo ", version, "\n");
        reply(out, RDC_CLI_VERSION, scratch);
        return;
    }
    size_t i = 0;
    for (; i < sizeof commands / sizeof commands[0]; ++i) {
        if (!strcmp(cmd, commands[i].name) || !strcmp(cmd, commands[i].alias)) break;
    }
    if (i == sizeof commands / sizeof commands[0]) {
        compose(scratch, unknown_prefix, cmd, unknown);
        reply(out, RDC_CLI_USAGE, scratch);
        return;
    }
    RdcCliAction action = commands[i].action;
    for (char **p = args; *p; ++p) {
        if (is_help(*p)) {
            reply(out, RDC_CLI_HELP, commands[i].usage);
            return;
        }
        if (action == RDC_CLI_RIDE) break;
    }
    if (action == RDC_CLI_CORRAL) {
        reply(out, action, "rodeo corral: package manager is a stub in v0\n"
              "fix: Rodeo v0 programs use the built-in standard library; no packages are required\n");
        return;
    }
    out->action = action;
    out->status = -1;
    if (action == RDC_CLI_RIDE) {
        if (*args && **args != '-') {
            out->path = *args++;
            if (*args && !strcmp(*args, "--")) ++args;
            out->argv = args;
            while (args[out->argc]) ++out->argc;
        }
    } else {
        for (; *args; ++args) {
            if (action == RDC_CLI_BRAND && !strcmp(*args, "-o")) {
                if (!*++args) {
                    reply(out, RDC_CLI_USAGE, "error: `-o` needs a path\nfix: rodeo brand file.rodeo -o out\n");
                    return;
                }
                out->output = *args;
            } else if ((action == RDC_CLI_ROPE || action == RDC_CLI_SADDLE) && !strcmp(*args, "--json")) {
                out->json = true;
            } else if (action != RDC_CLI_SADDLE && !out->path && **args != '-') {
                out->path = *args;
            }
        }
    }
    if (!out->path && commands[i].missing) reply(out, RDC_CLI_USAGE, commands[i].missing);
    else if (action == RDC_CLI_BRAND && !out->output) out->output = stem(scratch, out->path);
}

bool rdc_cli_parse(size_t argc, const char *const *argv, const char *version, RdcCli *out) {
    *out = (RdcCli){0};
    if (argc >= SIZE_MAX / sizeof(char *)) return false;
    size_t bytes = (argc + 1) * sizeof(char *);
    /* Reserve the argument vector, worst-case lossy UTF-8 and space for
     * one derived string (help, version, unknown command or file stem). */
    size_t extra = sizeof help + sizeof unknown + sizeof unknown_prefix;
    size_t v = strlen(version);
    if (v > SIZE_MAX - extra || bytes > SIZE_MAX - extra - v) return false;
    bytes += extra + v;
    size_t longest = 0;
    for (size_t i = 0; i < argc; ++i) {
        size_t n = strlen(argv[i]);
        if (n >= (SIZE_MAX - bytes) / 3) return false;
        bytes += 3 * n + 1;
        if (n > longest) longest = n;
    }
    if (3 * longest > SIZE_MAX - bytes) return false;
    char **words = malloc(bytes + 3 * longest);
    if (!words) return false;
    out->storage = words;
    char *p = (char *)(words + argc + 1);
    for (size_t i = 0; i < argc; ++i) {
        words[i] = p;
        p = lossy(p, (const unsigned char *)argv[i]);
    }
    words[argc] = NULL;
    dispatch(words, version, p, out);
    return true;
}

void rdc_cli_free(RdcCli *out) {
    free(out->storage);
    *out = (RdcCli){0};
}
