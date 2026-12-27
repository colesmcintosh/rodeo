#include "../repl_parse.h"

#include <assert.h>
#include <string.h>

static RdcLexed lexed;
static RdcParsedRepl parsed;

static void clear(void) {
    rdc_repl_free(&parsed);
    assert(parsed.kind == RDC_REPL_EMPTY && !parsed.storage && !parsed.errors);
    rdc_lex_free(&lexed);
}

static void parse(const char *src, RdcReplKind kind, const char *codes) {
    clear();
    assert(rdc_lex(src, strlen(src), &lexed) == RDC_LEX_OK && !lexed.error_count);
    assert(rdc_parse_repl(&lexed, &parsed) == RDC_PARSE_OK && parsed.kind == kind);
    for (const RdcBlockError *e = parsed.errors; e; e = e->next) {
        assert(e->diagnostic.code.len == 5 && !strncmp(e->diagnostic.code.data, codes, 5));
        codes += 5;
    }
    assert(!*codes);
}

static void entries(void) {
    parse("", RDC_REPL_EMPTY, "");
    parse("\n// 🐴\r\n  ", RDC_REPL_EMPTY, "");
    parse("\nfn add(x: i64) -> i64 {\nreturn x + 1\n}\n", RDC_REPL_ITEM, "");
    assert(parsed.as.item->kind == RDC_ITEM_FN && !parsed.as.item->next);
    assert(parsed.as.item->as.function.body->statements->kind == RDC_STMT_RETURN);
    parse("struct S { a: T }", RDC_REPL_ITEM, "");
    assert(parsed.as.item->kind == RDC_ITEM_STRUCT);
    parse("enum E {A B(v: T)}", RDC_REPL_ITEM, "");
    assert(parsed.as.item->kind == RDC_ITEM_ENUM);
    parse("let x: T = f<T>(x)?", RDC_REPL_STMT, "");
    assert(parsed.as.stmt->kind == RDC_STMT_LET && !parsed.as.stmt->next);
    parse("var i: i64 = 1", RDC_REPL_STMT, "");
    assert(parsed.as.stmt->kind == RDC_STMT_VAR);
    parse("xs[i] = value", RDC_REPL_STMT, "");
    assert(parsed.as.stmt->kind == RDC_STMT_ASSIGN);
    parse("if b {\nreturn\n} else { f() }", RDC_REPL_STMT, "");
    assert(parsed.as.stmt->kind == RDC_STMT_IF);
    parse("\n// note\n1 +\n  2 * 3\n", RDC_REPL_STMT, "");
    assert(parsed.as.stmt->kind == RDC_STMT_EXPR);
    assert(parsed.as.stmt->as.expr->as.pair.op->kind == RDC_PLUS);
    RdcSpan span = rdc_range_span(parsed.as.stmt->range);
    assert(span.start.line == 3 && span.end.line == 4 && span.end.column == 8);
    parse("break", RDC_REPL_STMT, ""); /* context checks belong to a later stage */
    assert(parsed.as.stmt->kind == RDC_STMT_BREAK);
}

static void recovery(void) {
    parse("let n = 2", RDC_REPL_EMPTY, "E0134E0167");
    assert(parsed.errors->diagnostic.span.start.column == 7);
    parse("1 +", RDC_REPL_EMPTY, "E0163");
    parse("struct S {} \n\nfn f() -> T {}", RDC_REPL_ITEM, "E0167");
    assert(!parsed.as.item->next && parsed.errors->diagnostic.span.start.line == 3);
    parse("return\nnext()", RDC_REPL_STMT, "E0167");
    assert(!parsed.as.stmt->next && !parsed.as.stmt->as.expr);
    parse("fn f() -> T { let n = 1\nreturn n }", RDC_REPL_ITEM, "E0134");
    assert(parsed.as.item->as.function.body->statements->kind == RDC_STMT_RETURN);
    parse("match x { true => break, false => continue }\nf()", RDC_REPL_STMT,
          "E0163E0163E0167");
    assert(parsed.as.stmt->as.match.arms->next);
    parse("if true {", RDC_REPL_EMPTY, "E0132");
    parse("}", RDC_REPL_EMPTY, "E0163E0167");
    clear();
}

static void continuation(void) {
    const char *const more[] = {
        "(", "if x {", "[1, 2", "[(])(", ")([",
        "// comment +", "//", "// ]\n[", "x // )\n{", "(\"\\\")\"",
        "\"unclosed +", "\"🐴\" +\t\n", "x -> ", "y ||", "a !=\r\n",
        "x +\xc2\x85", u8"x / \u00a0\u1680\u2003\u2028\u2029\u202f\u205f\u3000",
        "a // text\r(\n["
    };
    const char *const done[] = {
        "", " \r\n\t", "fn f() -> T {}", "([)]", ")(", "]][", "}", "a?",
        "x + // note", "x // (\r[", "// \"{[(", "\"(//[\"",
        "\"escaped \\\"{[\"", "\"unfinished (", "\"dangling\\", "\"\\\\\"",
        "x +🐴", u8"x +\u200b", u8"x +\ufeff", "x +\x1c"
    };
    for (size_t i = 0; i < sizeof more / sizeof more[0]; i++)
        assert(rdc_repl_needs_more(more[i], strlen(more[i])));
    for (size_t i = 0; i < sizeof done / sizeof done[0]; i++)
        assert(!rdc_repl_needs_more(done[i], strlen(done[i])));
    for (const char *op = "+-*/%=<>!&|,.:"; *op; op++) {
        const char bytes[] = {'x', *op, ' ', '\t', '\r', '\n', '\v', '\f'};
        assert(rdc_repl_needs_more(bytes, sizeof bytes));
    }
    assert(!rdc_repl_needs_more(NULL, 0));
    assert(!rdc_repl_needs_more("x+\0", 3));
    assert(rdc_repl_needs_more("x\0(", 3));
}

int main(void) {
    assert(rdc_parse_repl(&lexed, &parsed) == RDC_PARSE_INVALID_TOKENS);
    entries();
    recovery();
    continuation();
    assert(rdc_lex("@ 1", 3, &lexed) == RDC_LEX_OK && lexed.error_count);
    assert(rdc_parse_repl(&lexed, &parsed) == RDC_PARSE_OK && parsed.kind == RDC_REPL_STMT);
    rdc_repl_free(&parsed);
    lexed.token_count--;
    assert(rdc_parse_repl(&lexed, &parsed) == RDC_PARSE_INVALID_TOKENS);
    lexed.token_count++;
    clear();
}
