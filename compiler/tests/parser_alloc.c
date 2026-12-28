/* Exercise the standalone APIs before a higher-level caller can clean up. */
#include "../program.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t calls, fail_at, live, failures;

void *fault_malloc(size_t n) {
    if (++calls == fail_at) return NULL;
    void *p = malloc(n);
    assert(p);
    live++;
    return p;
}

void *fault_realloc(void *old, size_t n) {
    if (++calls == fail_at) return NULL;
    if (!old) live++;
    void *p = realloc(old, n);
    assert(p);
    return p;
}

void fault_free(void *p) {
    if (p) {
        assert(live);
        live--;
    }
    free(p);
}

/* Measure the path, fail each allocation once, then repeat the control. */
static void sweep(void (*run)(void)) {
    const size_t held = live;
    calls = fail_at = 0;
    run();
    const size_t count = calls;
    assert(count && live == held);
    for (fail_at = 1; fail_at <= count; ++fail_at) {
        calls = 0;
        run();
        assert(calls >= fail_at && live == held);
        failures++;
    }
    calls = fail_at = 0;
    run();
    assert(calls == count && live == held);
}

static char source[4096];
static size_t prefix;
static const struct {
    const char *text;
    RdcTokenKind kind;
    size_t errors;
} cases[] = {
    {"foo", RDC_IDENT, 0}, {"true", RDC_TRUE, 0}, {"1", RDC_INT, 0},
    {"1.25", RDC_FLOAT, 0}, {"3ms", RDC_DURATION, 0}, {"\"ok\"", RDC_STR, 0},
    {"+", RDC_PLUS, 0}, {"", RDC_EOF, 0}, {"\\", RDC_EOF, 1},
    {"@", RDC_EOF, 1}, {"\"\\x\"", RDC_STR, 1},
    /* Grow the diagnostic array with live messages and literal storage. */
    {"\"\\x\\x\\x\\x\\x\\x\\x\\x\\x\"", RDC_STR, 9}
};
static size_t index_in_cases;

static void lex(void) {
    RdcLexed out;
    RdcLexStatus status = rdc_lex(source, strlen(source), &out);
    if (fail_at) {
        assert(status == RDC_LEX_NO_MEMORY && !live);
        assert(!out.tokens && !out.errors && !out.storage);
        assert(!out.token_count && !out.error_count);
    } else {
        RdcTokenKind last = cases[index_in_cases].kind;
        assert(status == RDC_LEX_OK && out.error_count == cases[index_in_cases].errors);
        assert(out.token_count == prefix + 1 + (last != RDC_EOF));
        assert(out.tokens[prefix].kind == last);
        assert(out.tokens[out.token_count - 1].kind == RDC_EOF);
    }
    rdc_lex_free(&out);
}

static void lexer_cases(void) {
    /* Make each kind, including EOF, responsible for growing the token array. */
    for (prefix = 0; prefix <= 1024; prefix = prefix ? 2 * prefix : 8) {
        memset(source, '!', prefix);
        for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
            strcpy(source + prefix, cases[i].text);
            index_in_cases = i;
            sweep(lex);
        }
    }
}

static RdcLexed tokens;

static void expression(void) {
    RdcParsedExpr out;
    RdcParseStatus status = rdc_parse_expression(&tokens, &out);
    if (fail_at) {
        assert(status == RDC_PARSE_NO_MEMORY);
        assert(!out.blocks && !out.root && !out.error.code.data);
    } else {
        assert(status == RDC_PARSE_OK && !out.error.code.data);
        assert(out.root && out.root->kind == RDC_EXPR_BINARY);
    }
    rdc_expr_free(&out);
}

static void recovery(const RdcBlockError *e) {
    assert(e && !e->next);
    RdcText code = e->diagnostic.code;
    assert(code.len == 5 && !memcmp(code.data, "E0134", 5));
    RdcText message = e->diagnostic.message;
    const char expected[] = "missing type on `n`";
    assert(message.len == sizeof expected - 1 && !memcmp(message.data, expected, message.len));
}

static void block(void) {
    RdcParsedBlock out;
    RdcParseStatus status = rdc_parse_block(&tokens, &out);
    if (fail_at) {
        assert(status == RDC_PARSE_NO_MEMORY);
        assert(!out.root && !out.errors && !out.next && !out.storage);
    } else {
        assert(status == RDC_PARSE_OK && out.root && out.next->kind == RDC_EOF);
        recovery(out.errors);
    }
    rdc_block_free(&out);
}

static void program(void) {
    RdcParsedProgram out;
    RdcParseStatus status = rdc_parse_program(&tokens, &out);
    if (fail_at) {
        assert(status == RDC_PARSE_NO_MEMORY);
        assert(!out.items && !out.errors && !out.storage);
    } else {
        assert(status == RDC_PARSE_OK && out.items && out.items->kind == RDC_ITEM_FN);
        assert(out.items->next && out.items->next->kind == RDC_ITEM_STRUCT);
        recovery(out.errors);
    }
    rdc_program_free(&out);
}

static void parse(const char *src, void (*run)(void)) {
    assert(rdc_lex(src, strlen(src), &tokens) == RDC_LEX_OK && !tokens.error_count);
    sweep(run); /* Reuse the caller's token stream throughout the failures. */
    rdc_lex_free(&tokens);
    assert(!live);
}

static void parser_cases(void) {
    strcpy(source, "x");
    for (size_t i = 0; i < 128; i++) strcat(source, " + f<T>(x)");
    parse(source, expression);

    /* Retain a diagnostic across new statement and expression pages. */
    const char header[] = "fn kept() -> T ";
    strcpy(source, header);
    strcat(source, "{let n = 1\n");
    for (size_t i = 0; i < 128; i++) strcat(source, "f<T>(x)\n");
    strcat(source, "return x}");
    parse(source + strlen(header), block);
    strcat(source, "\nstruct Next {}");
    parse(source, program);
}

int main(int argc, char **argv) {
    assert(argc == 2);
    if (!strcmp(argv[1], "lexer")) lexer_cases();
    else if (!strcmp(argv[1], "parser")) parser_cases();
    else return 1;
    assert(!live && failures);
    printf("%s: %zu allocation failures checked\n", argv[1], failures);
}
