/* Standalone lexer probe. ASCII records keep NULs and float bits lossless. */
#include "../lexer.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const kinds[] = {
    "Ident", "Int", "Float", "Str", "Duration",
    "Let", "Var", "Fn", "Struct", "Enum", "Match", "For", "In",
    "Where", "If", "Else", "While", "Break", "Continue", "Return",
    "True", "False",
    "LParen", "RParen", "LBrace", "RBrace", "LBracket", "RBracket",
    "Comma", "Colon", "Dot", "DotDot", "Arrow", "Question", "Bang",
    "Plus", "Minus", "Star", "Slash", "Percent", "Eq", "EqEq",
    "BangEq", "Lt", "LtEq", "Gt", "GtEq", "AmpAmp", "PipePipe",
    "Newline", "Eof"
};

_Static_assert(sizeof kinds / sizeof kinds[0] == RDC_EOF + 1, "missing token kind");
_Static_assert(sizeof(double) == sizeof(uint64_t), "expected an f64 host");

static void span(RdcSpan s) {
    printf("%zu %zu %zu %zu %zu %zu ", s.start.offset, s.end.offset, s.start.line,
           s.start.column, s.end.line, s.end.column);
}

static void hex(const char *data, size_t len) {
    for (size_t i = 0; i < len; ++i) printf("%02x", (unsigned)(unsigned char)data[i]);
}

static void dump(const RdcLexed *out) {
    static const char *const units[] = {"ms", "s", "m", "h"};
    for (size_t i = 0; i < out->token_count; i++) {
        const RdcToken *t = &out->tokens[i];
        span(t->span);
        fputs(kinds[t->kind], stdout);
        switch (t->kind) {
            case RDC_IDENT: case RDC_STR:
                putchar(' ');
                hex(t->as.text.data, t->as.text.len);
                break;
            case RDC_INT: printf(" %" PRId64, t->as.integer); break;
            case RDC_FLOAT: {
                uint64_t bits;
                memcpy(&bits, &t->as.floating, sizeof bits);
                printf(" %016" PRIx64, bits);
                break;
            }
            case RDC_DURATION:
                printf(" %" PRId64 "%s", t->as.duration.amount, units[t->as.duration.unit]);
                break;
            default: break;
        }
        putchar('\n');
    }
    for (size_t i = 0; i < out->error_count; i++) {
        const RdcLexError *e = &out->errors[i];
        span(e->span);
        printf("%s ", e->code);
        hex(e->message, e->message_len);
        putchar(' ');
        hex(e->fix, strlen(e->fix));
        putchar('\n');
    }
}

int main(void) {
    char *src = NULL;
    size_t len = 0, cap = 0;
    while (!feof(stdin)) {
        if (len == cap) {
            if (cap > SIZE_MAX / 2) goto failed;
            cap = cap ? 2 * cap : 4096;
            char *p = realloc(src, cap);
            if (!p) goto failed;
            src = p;
        }
        len += fread(src + len, 1, cap - len, stdin);
        if (ferror(stdin)) goto failed;
    }
    RdcLexed out;
    RdcLexStatus status = rdc_lex(src, len, &out);
    if (status == RDC_LEX_NO_MEMORY) goto failed;
    if (status == RDC_LEX_INVALID_UTF8) {
        free(src);
        puts("E0403");
        return 1;
    }
    dump(&out);
    int result = out.error_count ? 1 : 0;
    rdc_lex_free(&out);
    free(src);
    return fflush(stdout) || ferror(stdout) ? 2 : result;

failed:
    free(src);
    fputs("lexer probe: allocation or input failure\n", stderr);
    return 2;
}
