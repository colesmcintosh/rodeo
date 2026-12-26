#ifndef RODEO_COMPILER_LEXER_H
#define RODEO_COMPILER_LEXER_H

#include <stddef.h>
#include <stdint.h>

/* Offsets count Unicode scalars from zero. Lines and columns start at one. */
typedef struct {
    size_t offset, line, column;
} RdcPosition;

typedef struct {
    RdcPosition start, end; /* exclusive end */
} RdcSpan;

typedef struct {
    const char *data;
    size_t len;
} RdcText;

typedef enum {
    RDC_IDENT, RDC_INT, RDC_FLOAT, RDC_STR, RDC_DURATION,
    RDC_LET, RDC_VAR, RDC_FN, RDC_STRUCT, RDC_ENUM, RDC_MATCH, RDC_FOR, RDC_IN,
    RDC_WHERE, RDC_IF, RDC_ELSE, RDC_WHILE, RDC_BREAK, RDC_CONTINUE, RDC_RETURN,
    RDC_TRUE, RDC_FALSE,
    RDC_LPAREN, RDC_RPAREN, RDC_LBRACE, RDC_RBRACE, RDC_LBRACKET, RDC_RBRACKET,
    RDC_COMMA, RDC_COLON, RDC_DOT, RDC_DOTDOT, RDC_ARROW, RDC_QUESTION, RDC_BANG,
    RDC_PLUS, RDC_MINUS, RDC_STAR, RDC_SLASH, RDC_PERCENT, RDC_EQ, RDC_EQEQ,
    RDC_BANGEQ, RDC_LT, RDC_LTEQ, RDC_GT, RDC_GTEQ, RDC_AMPAMP, RDC_PIPEPIPE,
    RDC_NEWLINE, RDC_EOF
} RdcTokenKind;

typedef enum { RDC_MS, RDC_S, RDC_M, RDC_H } RdcDurationUnit;

typedef struct {
    RdcTokenKind kind;
    RdcSpan span;
    union {
        RdcText text; /* identifier or decoded string, may contain NUL */
        int64_t integer;
        struct {
            double floating;
            const char *spelling; /* NUL-terminated decimal in lexer storage */
        };
        struct {
            int64_t amount;
            RdcDurationUnit unit;
        } duration;
    } as;
} RdcToken;

typedef struct {
    RdcSpan span;
    const char *code;
    char *message;
    size_t message_len;
    const char *fix;
} RdcLexError;

typedef struct {
    RdcToken *tokens;
    size_t token_count;
    RdcLexError *errors;
    size_t error_count;
    char *storage;
} RdcLexed;

typedef enum {
    RDC_LEX_OK, RDC_LEX_INVALID_UTF8, RDC_LEX_NO_MEMORY
} RdcLexStatus;

/* The input is borrowed until rdc_lex_free. No terminator is needed.
 * As in a C program at startup, LC_NUMERIC must be "C" for decimal literals.
 * OK includes recoverable errors and exactly one EOF. Failure leaves out empty. */
RdcLexStatus rdc_lex(const char *source, size_t len, RdcLexed *out);
void rdc_lex_free(RdcLexed *out);

#endif
