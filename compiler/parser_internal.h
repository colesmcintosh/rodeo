#ifndef RODEO_PARSER_INTERNAL_H
#define RODEO_PARSER_INTERNAL_H

#include "expr.h"

#include <stdbool.h>
#include <string.h>

typedef struct Parser Parser;

struct Parser {
    const RdcToken *at; /* final EOF is a sentinel and is never consumed */
    RdcParsedExpr *out;
    bool oom;
    bool no_struct;
    unsigned excess;
    void (*diagnostic)(Parser *, RdcExprError);
    bool (*recover_match)(Parser *, unsigned);
};

RdcType *rdc_consume_type(Parser *p, unsigned depth);
RdcExpr *rdc_consume_expr(Parser *p, unsigned depth);
RdcExpr *rdc_consume_standalone(Parser *p);
RdcExpr *rdc_condition(Parser *p, unsigned depth);

static inline void report(Parser *p, RdcSpan span, const char *code, const char *msg, const char *fix) {
    RdcExprError error = {
        .span = span, .code = {code, strlen(code)},
        .message = {msg, strlen(msg)}, .fix = {fix, strlen(fix)}
    };
    if (p->diagnostic) p->diagnostic(p, error);
    else p->out->error = error;
}

static inline bool enter(Parser *p, unsigned depth) {
    if (depth + p->excess < 256) return true;
    /* A rejected enter_nesting in the reference has no matching leave.
     * Preserve the remaining budget when block recovery continues. */
    if (p->excess < 256) p->excess++;
    report(p, p->at->span, "E0166", "expression nesting is too deep",
           "reduce nested parentheses, lists, or blocks");
    return false;
}

static inline bool take(Parser *p, RdcTokenKind kind) {
    if (p->at->kind != kind) return false;
    p->at++;
    return true;
}

static inline bool expect(Parser *p, RdcTokenKind kind, const char *code, const char *msg) {
    if (take(p, kind)) return true;
    const char *fix = "write an identifier here";
    switch (kind) {
        case RDC_LPAREN: fix = "insert `(`"; break;
        case RDC_ARROW: fix = "insert `->`"; break;
        case RDC_EQ: fix = "insert `=`"; break;
        case RDC_IN: fix = "insert `in`"; break;
        case RDC_LBRACE: fix = "insert `{`"; break;
        case RDC_GT: fix = "insert `>`"; break;
        case RDC_COLON: fix = "insert `:`"; break;
        case RDC_RPAREN: fix = "insert `)`"; break;
        case RDC_RBRACKET: fix = "insert `]`"; break;
        case RDC_RBRACE: fix = "insert `}`"; break;
        default: break;
    }
    report(p, p->at->span, code, msg, fix);
    return false;
}

static inline void newlines(Parser *p) {
    while (take(p, RDC_NEWLINE)) {}
}

static inline bool comma(Parser *p) {
    newlines(p);
    if (!take(p, RDC_COMMA)) return false;
    newlines(p);
    return true;
}

#endif
