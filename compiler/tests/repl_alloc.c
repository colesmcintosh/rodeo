/* Optional fault-injection test. Redirect malloc only in parser objects.
 * See repl_parse.md for the separate compilation steps. */
#include "../repl_parse.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

static size_t calls, fail_at;

void *rdc_test_malloc(size_t size) {
    return ++calls == fail_at ? NULL : malloc(size);
}

static void check(const char *src, RdcReplKind kind, size_t errors) {
    RdcLexed lexed;
    assert(rdc_lex(src, strlen(src), &lexed) == RDC_LEX_OK && !lexed.error_count);
    calls = fail_at = 0;
    RdcParsedRepl entry;
    assert(rdc_parse_repl(&lexed, &entry) == RDC_PARSE_OK && entry.kind == kind);
    size_t count = 0;
    for (const RdcBlockError *e = entry.errors; e; e = e->next) count++;
    assert(count == errors);
    rdc_repl_free(&entry);

    const size_t allocations = calls;
    assert(allocations); /* ensure redirection was active */
    for (fail_at = 1; fail_at <= allocations; fail_at++) {
        calls = 0;
        assert(rdc_parse_repl(&lexed, &entry) == RDC_PARSE_NO_MEMORY);
        assert(entry.kind == RDC_REPL_EMPTY && !entry.storage && !entry.errors);
        rdc_repl_free(&entry);
    }
    rdc_lex_free(&lexed);
}

int main(void) {
    check("", RDC_REPL_EMPTY, 0);
    check("let n = 1", RDC_REPL_EMPTY, 2);
    check("let n: i64 = 1\nreturn n", RDC_REPL_STMT, 1);
    check("enum E { A(x: T, y: !V), B }", RDC_REPL_ITEM, 0);
    check("match x { A(v: T) => return v, _ => { break } }", RDC_REPL_STMT, 0);

    static char src[32768];
    const char line[] = "let n: T = f<T>(x)?\n";
    const char bad[] = "var missing = false\n";
    strcpy(src, "fn read() -> T {\n");
    for (size_t i = 0; i < 512; i++) strcat(src, line);
    strcat(src, "return x\n}");
    check(src, RDC_REPL_ITEM, 0);
    strcpy(src, "fn read() -> T {\n");
    for (size_t i = 0; i < 128; i++) {
        strcat(src, line);
        strcat(src, bad);
    }
    strcat(src, "return x\n}\nstruct Next {}");
    check(src, RDC_REPL_ITEM, 129);
}
