#ifndef RODEO_BLOCK_INTERNAL_H
#define RODEO_BLOCK_INTERNAL_H

#include "program.h"
#include "parser_internal.h"

/* One cursor, nesting budget, error list and pair of arenas per parse.
 * Even discarded declarations live until the entire parse is released. */
typedef union {
    RdcStmt stmt;
    RdcBlock block;
    RdcMatchArm arm;
    RdcPayload payload;
    RdcItem item;
    RdcVariant variant;
} RdcSyntaxCell;

struct RdcBlockStorage {
    Parser parser; /* first member, also passed to the expression parser */
    RdcParsedExpr expressions;
    struct RdcSyntaxPage *pages;
    RdcBlockError *errors, **tail;
};

RdcParseStatus rdc_parser_start(const RdcLexed *lexed, struct RdcBlockStorage **storage);
void rdc_parser_free(struct RdcBlockStorage *storage);
RdcSyntaxCell *rdc_syntax_alloc(Parser *p);
RdcBlock *rdc_consume_block(Parser *p, unsigned depth);
RdcStmt *rdc_consume_stmt(Parser *p, unsigned depth);
bool rdc_item_start(RdcTokenKind kind);
RdcItem *rdc_consume_item(Parser *p);

#endif
