#include "../repl_input.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static RdcReplInput input;

#ifdef TEST_ALLOC
static size_t calls, fail_at, failures;
void *test_malloc(size_t size) {
    return ++calls == fail_at ? NULL : malloc(size);
}
void *test_realloc(void *old, size_t size) {
    return ++calls == fail_at ? NULL : realloc(old, size);
}
#endif

static void empty(void) {
    assert(!input.source && !input.len && input.kind == RDC_INPUT_EMPTY);
    assert(!input.lexed.tokens && !input.lexed.errors && !input.lexed.storage);
    assert(!input.parsed.storage && !input.parsed.errors);
    assert(!input.diagnostics.items && !input.diagnostics.count);
}

static void check(const char *src, RdcInputKind kind, const char *codes) {
    rdc_repl_input_free(&input);
    empty();
    size_t len = strlen(src);
#ifdef TEST_ALLOC
    calls = fail_at = 0;
    assert(rdc_repl_input(src, len, &input) == RDC_INPUT_OK);
    size_t allocations = calls;
    rdc_repl_input_free(&input);
    for (fail_at = 1; fail_at <= allocations; fail_at++) {
        calls = 0;
        assert(rdc_repl_input(src, len, &input) == RDC_INPUT_NO_MEMORY);
        empty();
        failures++;
    }
    fail_at = 0;
#endif
    assert(rdc_repl_input(src, len, &input) == RDC_INPUT_OK);
    assert(input.source != src && input.len == len && !memcmp(input.source, src, len + 1));
    assert(input.kind == kind && strlen(codes) == 5 * input.diagnostics.count);
    for (size_t i = 0; i < input.diagnostics.count; i++) {
        RdcDiagnostic d = input.diagnostics.items[i];
        assert(d.file.len == 8 && !memcmp(d.file.data, "<saddle>", 8));
        assert(d.code.len == 5 && !memcmp(d.code.data, codes + 5 * i, 5));
        assert(!d.expected.data && !d.actual.data && d.message.len && d.fix.len);
    }
}

int main(void) {
    check("", RDC_INPUT_EMPTY, "");
    check("\t\v\f\r\n \xc2\x85\u00a0\u1680\u2007\u2028\u2029\u202f\u205f\u3000",
          RDC_INPUT_EMPTY, "");
    assert(!input.lexed.tokens);
    check("\u2003x", RDC_INPUT_STMT, "E0001");
    check("// note 🐴\n", RDC_INPUT_EMPTY, "");
    assert(input.lexed.tokens && input.parsed.storage);
    check("let = @;", RDC_INPUT_STMT, "E0001E0003");
    assert(!input.parsed.storage);
    check("struct X { x T }", RDC_INPUT_STMT, "E0106E0167");
    check("fn main() -> void {} 1", RDC_INPUT_STMT, "E0167");
    check("break 1", RDC_INPUT_STMT, "E0167");
    check("fn main() -> void { let n = 2\n}", RDC_INPUT_STMT, "E0134");
    check("\n  fn main() -> void {\n}\n", RDC_INPUT_ITEM, "E0501");
    RdcSpan span = input.diagnostics.items[0].span;
    assert(span.start.line == 2 && span.start.column == 3);
    assert(span.end.line == 3 && span.end.column == 2);
    check("return \"🐴\"", RDC_INPUT_STMT, "E0502");
    assert(input.diagnostics.items[0].span.end.column == 11);
    check("break", RDC_INPUT_STMT, "E0502");
    check("continue", RDC_INPUT_STMT, "E0502");
    check("struct main {}", RDC_INPUT_ITEM, "");
    check("enum main { A }", RDC_INPUT_ITEM, "");
    check("fn main2() -> void { return }", RDC_INPUT_ITEM, "");
    check("while true { break\ncontinue }", RDC_INPUT_STMT, "");
    check("if true { return }", RDC_INPUT_STMT, "");
    check("let x: i64 = false", RDC_INPUT_STMT, ""); /* type checking comes later */
    check("x = 2", RDC_INPUT_STMT, "");
    check("unknown(1)", RDC_INPUT_EXPR, "");
    assert(input.parsed.as.stmt->as.expr->kind == RDC_EXPR_CALL);
    char buf[] = "let owned: str = \"abc\"";
    check(buf, RDC_INPUT_STMT, "");
    memset(buf, 'x', sizeof buf);
    RdcText name = input.parsed.as.stmt->as.binding.name->as.text;
    assert(name.len == 5 && !memcmp(name.data, "owned", 5));
    rdc_repl_input_free(&input);

    assert(rdc_repl_input("\0", 1, &input) == RDC_INPUT_OK);
    const char message[] = "unexpected character `\0`";
    RdcText msg = input.diagnostics.items[0].message;
    assert(msg.len == sizeof message - 1 && !memcmp(msg.data, message, msg.len));
    rdc_repl_input_free(&input);
    const char *bad[] = {"\x85", "\xa0", "\xc0\xa0", "\xe0\x80\xa0", "\xf2\x80\x80"};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        assert(rdc_repl_input(bad[i], strlen(bad[i]), &input) == RDC_INPUT_INVALID_UTF8);
        empty();
    }
    assert(rdc_repl_input(NULL, 1, &input) == RDC_INPUT_INVALID_ARGUMENT);
    assert(rdc_repl_input("", SIZE_MAX, &input) == RDC_INPUT_NO_MEMORY);
    empty();
    static char large[65536];
    memset(large, '@', sizeof large);
    assert(rdc_repl_input(large, sizeof large, &input) == RDC_INPUT_OK);
    assert(input.diagnostics.count == sizeof large && !input.parsed.storage);
    rdc_repl_input_free(&input);
    memset(large, '(', sizeof large);
    assert(rdc_repl_input(large, sizeof large, &input) == RDC_INPUT_OK);
    assert(input.diagnostics.count && input.parsed.storage);
    rdc_repl_input_free(&input);
    empty();
#ifdef TEST_ALLOC
    printf("%zu allocation failures checked\n", failures);
#endif
}
