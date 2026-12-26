#ifndef RODEO_COMPILER_EXPR_H
#define RODEO_COMPILER_EXPR_H

#include "lexer.h"

typedef struct RdcExpr RdcExpr;
typedef struct RdcType RdcType;
typedef struct RdcArg RdcArg;

/* Inclusive token bounds. Source positions still have an exclusive end. */
typedef struct {
    const RdcToken *first, *last;
} RdcRange;

static inline RdcSpan rdc_range_span(RdcRange range) {
    return (RdcSpan){range.first->span.start, range.last->span.end};
}

typedef enum {
    RDC_TYPE_NAMED, RDC_TYPE_RESULT, RDC_TYPE_LIST, RDC_TYPE_MAP
} RdcTypeKind;

struct RdcType {
    RdcRange range;
    RdcTypeKind kind;
    const RdcToken *member; /* optional second part of a qualified name */
    RdcType *children; /* type arguments, inner type, or map key followed by value */
    RdcType *next;
};

/* Ordered arguments, struct fields, list items or map entries. */
struct RdcArg {
    const RdcToken *name; /* optional on calls, required on struct fields */
    RdcExpr *key;         /* map only */
    RdcExpr *value;
    RdcArg *next;
};

typedef enum {
    RDC_EXPR_ATOM, RDC_EXPR_GROUP, RDC_EXPR_UNARY, RDC_EXPR_BINARY,
    RDC_EXPR_FIELD, RDC_EXPR_INDEX, RDC_EXPR_TRY, RDC_EXPR_CALL,
    RDC_EXPR_LIST, RDC_EXPR_MAP, RDC_EXPR_STRUCT,
    RDC_EXPR_RECOVERED /* placeholder for a rejected match in expression position */
} RdcExprKind;

struct RdcExpr {
    RdcRange range;
    RdcExprKind kind;
    /* Atoms borrow range.first, including its decoded literal payload. */
    union {
        RdcExpr *inner; /* group, unary (operator at first), try, field (name at last) */
        struct {
            RdcExpr *left, *right;
            const RdcToken *op; /* binary operator or opening index bracket */
        } pair;
        struct {
            RdcExpr *base; /* callee or struct name, otherwise NULL */
            RdcType *types;
            RdcArg *args;
        } sequence;
    } as;
};

typedef struct {
    RdcSpan span;
    RdcText code, message, fix; /* borrowed for the lifetime of the parse result */
} RdcExprError;

typedef struct {
    RdcExpr *root;
    RdcExprError error; /* code.data is NULL on successful syntax */
    struct RdcExprBlock *blocks;
} RdcParsedExpr;

typedef enum {
    RDC_PARSE_OK, RDC_PARSE_INVALID_TOKENS, RDC_PARSE_NO_MEMORY
} RdcParseStatus;

/* Parse one standalone expression as in parser::parse_expression. Keep the
 * lexed tokens and source alive until rdc_expr_free. OK includes syntax
 * diagnostics. Check error.code.data even if a trailing-token error left a root.
 * Lexer errors remain in the caller's RdcLexed. */
RdcParseStatus rdc_parse_expression(const RdcLexed *lexed, RdcParsedExpr *out);
void rdc_expr_free(RdcParsedExpr *out);

#endif
