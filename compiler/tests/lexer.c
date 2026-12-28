/* Standalone checks for hosts without the Rust reference. */
#include "../lexer.h"

#include <assert.h>
#include <string.h>

static void check_literals(void) {
    /* Deliberately no NUL at the end, and a NUL inside a string. */
    const char src[] = {'1', '.', '5', 'e', '2', ' ', '"', 0, '\\', 'n', '"', '2', 'm', 's'};
    RdcLexed out;
    assert(rdc_lex(src, sizeof src, &out) == RDC_LEX_OK);
    assert(out.token_count == 5 && out.error_count == 0);
    const RdcToken *t = out.tokens;
    assert(t[0].kind == RDC_FLOAT && t[0].as.floating == 1.5);
    assert(!strcmp(t[0].as.spelling, "1.5"));
    assert(t[1].kind == RDC_IDENT && t[1].as.text.len == 2);
    assert(!memcmp(t[1].as.text.data, "e2", 2));
    assert(t[2].kind == RDC_STR && t[2].as.text.len == 2);
    assert(!memcmp(t[2].as.text.data, "\0\n", 2));
    assert(t[3].kind == RDC_DURATION && t[3].as.duration.unit == RDC_MS);
    assert(t[3].as.duration.amount == 2);
    assert(t[4].kind == RDC_EOF && t[4].span.start.offset == sizeof src);
    rdc_lex_free(&out);
    const char adjacent[] = "2.50\"🐴\"0.125";
    assert(rdc_lex(adjacent, sizeof adjacent - 1, &out) == RDC_LEX_OK);
    assert(!out.error_count && out.token_count == 4);
    assert(!strcmp(out.tokens[0].as.spelling, "2.50"));
    assert(out.tokens[1].as.text.len == 4 && !memcmp(out.tokens[1].as.text.data, "🐴", 4));
    assert(!strcmp(out.tokens[2].as.spelling, "0.125"));
    rdc_lex_free(&out);
}

static void check_token_growth(void) {
    /* Seven tokens per group shift the payload kinds across growth boundaries. */
    static const char group[] = "let x 1 2.50 3ms \"ok\" + ";
    enum { width = sizeof group - 1, groups = 10 };
    char src[groups * width];
    for (size_t i = 0; i < groups; ++i) memcpy(src + i * width, group, width);
    RdcLexed out;
    assert(rdc_lex(src, sizeof src, &out) == RDC_LEX_OK);
    assert(!out.error_count && out.token_count == 7 * groups + 1);
    for (size_t i = 0; i < groups; ++i) {
        const RdcToken *t = out.tokens + 7 * i;
        assert(t[0].kind == RDC_LET && t[0].span.start.offset == i * width);
        assert(t[1].kind == RDC_IDENT && t[1].as.text.len == 1);
        assert(t[1].as.text.data == src + i * width + 4);
        assert(t[2].kind == RDC_INT && t[2].as.integer == 1);
        assert(t[3].kind == RDC_FLOAT && t[3].as.floating == 2.5);
        assert(!strcmp(t[3].as.spelling, "2.50"));
        assert(t[4].kind == RDC_DURATION && t[4].as.duration.amount == 3);
        assert(t[4].as.duration.unit == RDC_MS);
        assert(t[5].kind == RDC_STR && t[5].as.text.len == 2);
        assert(!memcmp(t[5].as.text.data, "ok", 2));
        assert(t[6].kind == RDC_PLUS);
    }
    assert(out.tokens[7 * groups].kind == RDC_EOF);
    rdc_lex_free(&out);
}

static void check_recovery(void) {
    const char src[] = "// \xf0\x9f\x90\x8e\r\n\"\xc3\xa9\\q\"; 9223372036854775808 2562047788016h 1..2";
    RdcLexed out;
    assert(rdc_lex(src, sizeof src - 1, &out) == RDC_LEX_OK);
    assert(out.token_count == 6 && out.error_count == 4);
    const RdcToken *t = out.tokens;
    assert(t[0].kind == RDC_NEWLINE && t[0].span.start.offset == 5);
    assert(t[1].kind == RDC_STR && t[1].as.text.len == 3);
    assert(!memcmp(t[1].as.text.data, "\xc3\xa9q", 3));
    assert(t[2].kind == RDC_INT && t[2].as.integer == 1);
    assert(t[3].kind == RDC_DOTDOT);
    assert(t[4].kind == RDC_INT && t[4].as.integer == 2);
    const RdcLexError *e = out.errors;
    assert(!strcmp(e[0].code, "E0007"));
    assert(e[0].span.start.line == 2 && e[0].span.start.column == 4);
    assert(e[0].span.start.offset == 9 && e[0].span.end.offset == 9);
    assert(!strcmp(e[1].code, "E0003"));
    assert(!strcmp(e[2].code, "E0004"));
    assert(!strcmp(e[3].code, "E0005"));
    rdc_lex_free(&out);
}

static void check_utf8(void) {
    const char *bad[] = {
        "\x80", "\xc0\x80", "\xc2", "\xe0\x9f\xbf", "\xe2\x82", "\xed\xa0\x80",
        "\xf0\x80\x80\x80", "\xf4\x90\x80\x80", "\xf5\x80\x80\x80", "// \xff", "\"\xc2\""
    };
    RdcLexed out;
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        assert(rdc_lex(bad[i], strlen(bad[i]), &out) == RDC_LEX_INVALID_UTF8);
        assert(!out.tokens && !out.errors && !out.storage);
        rdc_lex_free(&out);
    }
    assert(rdc_lex(NULL, 0, &out) == RDC_LEX_OK);
    assert(out.token_count == 1 && out.tokens[0].kind == RDC_EOF);
    rdc_lex_free(&out);
}

int main(void) {
    check_literals();
    check_token_growth();
    check_recovery();
    check_utf8();
}
