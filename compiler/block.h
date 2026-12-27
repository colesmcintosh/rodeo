#ifndef RODEO_COMPILER_BLOCK_H
#define RODEO_COMPILER_BLOCK_H

#include "expr.h"

typedef struct RdcStmt RdcStmt;
typedef struct RdcMatchArm RdcMatchArm;
typedef struct RdcPayload RdcPayload;

typedef struct {
    RdcRange range;
    RdcStmt *statements;
} RdcBlock;

struct RdcPayload {
    const RdcToken *name;
    RdcType *type;
    RdcPayload *next;
};

typedef enum {
    RDC_PATTERN_WILDCARD, RDC_PATTERN_BOOL, RDC_PATTERN_VARIANT
} RdcPatternKind;

struct RdcMatchArm {
    RdcRange range, pattern; /* pattern.first carries the variant name or bool */
    RdcPatternKind kind;
    RdcPayload *bindings;
    RdcBlock *block;
    RdcStmt *statement; /* when block is NULL, including RDC_STMT_EXPR */
    RdcMatchArm *next;
};

typedef enum {
    RDC_STMT_LET, RDC_STMT_VAR, RDC_STMT_ASSIGN, RDC_STMT_RETURN,
    RDC_STMT_BREAK, RDC_STMT_CONTINUE, RDC_STMT_EXPR, RDC_STMT_IF,
    RDC_STMT_WHILE, RDC_STMT_FOR, RDC_STMT_MATCH
} RdcStmtKind;

struct RdcStmt {
    RdcStmtKind kind;
    RdcRange range;
    RdcStmt *next;
    union {
        struct {
            const RdcToken *name;
            RdcType *type;
            RdcExpr *value;
        } binding;
        struct {
            RdcExpr *target, *value;
        } assign;
        RdcExpr *expr; /* expression statement or optional return value */
        struct {
            RdcExpr *condition;
            RdcBlock *body, *otherwise;
            RdcStmt *else_if;
        } control;
        struct {
            const RdcToken *name;
            RdcType *type;
            RdcExpr *iter, *end, *filter; /* end is set only for a range */
            RdcBlock *body;
        } loop;
        struct {
            RdcExpr *value;
            RdcMatchArm *arms;
        } match;
    } as;
};

typedef struct RdcBlockError {
    RdcExprError diagnostic;
    struct RdcBlockError *next;
} RdcBlockError;

typedef struct {
    RdcBlock *root;
    const RdcToken *next; /* first unconsumed token */
    RdcBlockError *errors;
    struct RdcBlockStorage *storage;
} RdcParsedBlock;

/* Read one block starting at the first token, leaving trailing input alone.
 * Keep the EOF-terminated lexer result and source alive until rdc_block_free.
 * On RDC_PARSE_OK check errors before using the (possibly recovered) tree. */
RdcParseStatus rdc_parse_block(const RdcLexed *lexed, RdcParsedBlock *out);
void rdc_block_free(RdcParsedBlock *out);

typedef struct {
    RdcExpr *root;
    RdcBlockError *errors;
    struct RdcBlockStorage *storage;
} RdcParsedInterpolation;

/* Parse one standalone expression with full match recovery and ordered
 * diagnostics. Keep the input and tokens alive until rdc_interpolation_free.
 * Use root only on RDC_PARSE_OK with no errors. */
RdcParseStatus rdc_parse_interpolation(const RdcLexed *lexed, RdcParsedInterpolation *out);
void rdc_interpolation_free(RdcParsedInterpolation *out);

#endif
