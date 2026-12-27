#include "../repl.h"

#include <assert.h>
#include <string.h>

typedef struct {
    RdcReplAction action;
    const char *input;
} Event;

typedef struct {
    const Event *events;
    size_t remaining;
    const char **lines;
} Script;

static void check_text(RdcText text, const char *expected) {
    assert(text.len == strlen(expected));
    assert(!text.len || !memcmp(text.data, expected, text.len));
}

static RdcReplStatus record(const RdcRepl *r, RdcReplAction action, RdcText input) {
    Script *script = r->context;
    assert(script->remaining);
    --script->remaining;
    const Event *event = script->events++;
    assert(event->action == action);
    check_text(input, event->input);
    return RDC_REPL_OK;
}

static void history(void *context, RdcText line) {
    Script *script = context;
    assert(script && script->lines && *script->lines);
    check_text(line, *script->lines++);
}

static void expect(FILE *stream, const char *expected) {
    rewind(stream);
    while (*expected) assert(fgetc(stream) == (unsigned char)*expected++);
    assert(fgetc(stream) == EOF && feof(stream));
    assert(fclose(stream) == 0);
}

static void run(RdcReplMode mode, const char *source, Script *script,
                RdcReplStatus status, const char *out, const char *err) {
    FILE *in = tmpfile();
    RdcRepl r = {mode, tmpfile(), tmpfile(), script, script ? record : NULL, history};
    assert(in && r.out && r.err);
    assert(fputs(source, in) >= 0);
    rewind(in);
    assert(rdc_repl_run(in, &r) == status);
    if (script) {
        assert(!script->remaining);
        assert(!script->lines || !*script->lines);
    }
    assert(fclose(in) == 0);
    expect(r.out, out);
    expect(r.err, err);
}

static void commands(void) {
    const Event events[] = {
        {RDC_REPL_TYPE, "a +\n b"}, {RDC_REPL_LOAD, "dir/my file"},
        {RDC_REPL_SAVE, "out file"}, {RDC_REPL_DEFS, ""}, {RDC_REPL_RESET, ""},
        {RDC_REPL_EVAL, "  f(\n\n  [1, 2])  "}, {RDC_REPL_EVAL, "x // {"},
        {RDC_REPL_EVAL, "\"\\\"(\""}, {RDC_REPL_EVAL, ")("}, {RDC_REPL_EVAL, "last\r"}
    };
    Script script = {events, sizeof events / sizeof *events, NULL};
    run(RDC_REPL_LINES, "\u3000:type\ta +\n b\u3000\n:load\u00a0dir/my file\n:save out file\r\n"
        ":defs x\n:reset ignored\n  f(\r\n\r\n  [1, 2])  \nx // {\n\"\\\"(\"\n)(\nlast\r",
        &script, RDC_REPL_OK, "", "");
    run(RDC_REPL_LINES, ":type\n:load\n:save\n:history\n:exit\nignored", NULL, RDC_REPL_OK, "",
        "error: `:type` needs an expression\nfix: :type 1 + 2\n"
        "error: `:load` needs a path\nfix: :load script.rodeo\n"
        "error: `:save` needs a path\nfix: :save session.rodeo\n"
        "error: unknown command `:history`\nfix: type `:help`\n");
    run(RDC_REPL_LINES, ":help (\n:quit\n", NULL, RDC_REPL_OK, "", "");
    run(RDC_REPL_LINES, " \t\n\xed\xa0\x80\n:help", NULL, RDC_REPL_OK, "", "");
    run(RDC_REPL_LINES, ":reset", NULL, RDC_REPL_UNAVAILABLE, "", "");
    run(RDC_REPL_LINES, "n\n:help", NULL, RDC_REPL_UNAVAILABLE, "", "");
}

static void prompts(void) {
    const Event events[] = {{RDC_REPL_EVAL, "{\n  x\n}"}, {RDC_REPL_RESET, ""}};
    const char *lines[] = {"", "{", "  x", "}", ":reset", ":quit", NULL};
    Script script = {events, sizeof events / sizeof *events, lines};
    run(RDC_REPL_PROMPTS, "\n{\n  x\n}\n:reset\n:quit\n:help", &script, RDC_REPL_OK,
        "saddle> saddle> ...... ...... saddle> saddle> ", "");
    const char *unfinished[] = {"1 +", NULL};
    Script eof = {NULL, 0, unfinished};
    run(RDC_REPL_PROMPTS, "1 +", &eof, RDC_REPL_OK, "saddle> ...... ", "");
}

static void json(void) {
    const Event events[] = {
        {RDC_REPL_EVAL, " x + "}, {RDC_REPL_EVAL, "f(\n1)"}, {RDC_REPL_TYPE, ""},
        {RDC_REPL_LOAD, ""}, {RDC_REPL_SAVE, ""}, {RDC_REPL_RESET, ""}
    };
    Script script = {events, sizeof events / sizeof *events, NULL};
    run(RDC_REPL_JSON, "\n x + \r\n{\"input\":\"f(\\n1)\"}\n:type\n:load\n:save\n"
        "{\"input\" : \"\\t:reset\"}\n:quit\n:help", &script, RDC_REPL_OK,
        "{\"ok\":true,\"value\":null,\"type\":null,\"stdout\":\"\",\"diagnostics\":[]}\n", "");
    run(RDC_REPL_JSON, ":reset\n:help", NULL, RDC_REPL_UNAVAILABLE, "", "");
    run(RDC_REPL_JSON, "{}\n:bad\"\x7f\n:exit\n:help", NULL, RDC_REPL_OK,
        "{\"ok\":false,\"value\":null,\"type\":null,\"stdout\":\"\",\"diagnostics\":["
        "{\"code\":\"E0504\",\"severity\":\"error\",\"message\":\"JSON input needs an `input` string field\","
        "\"fix\":\"send one Rodeo input per line, or a JSON object with an input field\"}]}\n"
        "{\"ok\":false,\"value\":null,\"type\":null,\"stdout\":\"\",\"diagnostics\":["
        "{\"code\":\"E0506\",\"severity\":\"error\",\"message\":\"unknown command `:bad\\\"\\u007f`\","
        "\"fix\":\"type `:help`\"}]}\n"
        "{\"ok\":true,\"value\":null,\"type\":null,\"stdout\":\"\",\"diagnostics\":[]}\n", "");
}

int main(int argc, char **argv) {
    if (argc == 2) {
        /* Transcript probe without any session callbacks. */
        RdcRepl r = {.mode = RDC_REPL_LINES, .out = stdout, .err = stderr};
        if (!strcmp(argv[1], "--json")) r.mode = RDC_REPL_JSON;
        else if (!strcmp(argv[1], "--prompts")) r.mode = RDC_REPL_PROMPTS;
        else if (strcmp(argv[1], "--pipe")) return 2;
        return (int)rdc_repl_run(stdin, &r);
    }
    commands();
    prompts();
    json();
    static char long_input[65540];
    memset(long_input, 'x', sizeof long_input - 1);
    long_input[65535] = '+';
    long_input[65536] = '\n';
    const Event event = {RDC_REPL_EVAL, long_input};
    Script script = {&event, 1, NULL};
    run(RDC_REPL_LINES, long_input, &script, RDC_REPL_OK, "", "");
}
