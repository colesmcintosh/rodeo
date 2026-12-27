#ifndef RODEO_COMPILER_REPL_PARSE_H
#define RODEO_COMPILER_REPL_PARSE_H

#include "program.h"

#include <stdbool.h>

typedef enum {
    RDC_REPL_EMPTY, RDC_REPL_ITEM, RDC_REPL_STMT
} RdcReplKind;

typedef struct {
    RdcReplKind kind;
    union {
        RdcItem *item;
        RdcStmt *stmt; /* includes RDC_STMT_EXPR for a bare expression */
    } as;
    RdcBlockError *errors;
    struct RdcBlockStorage *storage;
} RdcParsedRepl;

/* True only for empty input or entirely Unicode White_Space. */
bool rdc_repl_blank(const char *source, size_t len);

/* Inspect the pending UTF-8 input without lexing or allocating. */
bool rdc_repl_needs_more(const char *source, size_t len);

/* Parse one entry independently of the continuation heuristic. Keep source
 * and lexed tokens alive until rdc_repl_free. Check errors even for EMPTY
 * or a returned node, and check the lexer's separate error_count. */
RdcParseStatus rdc_parse_repl(const RdcLexed *lexed, RdcParsedRepl *out);
void rdc_repl_free(RdcParsedRepl *out);

#endif
