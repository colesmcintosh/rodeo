#ifndef RODEO_COMPILER_REPL_INPUT_H
#define RODEO_COMPILER_REPL_INPUT_H

#include "diagnostic.h"
#include "repl_parse.h"

typedef enum {
    RDC_INPUT_EMPTY, RDC_INPUT_ITEM, RDC_INPUT_STMT, RDC_INPUT_EXPR
} RdcInputKind;

typedef struct {
    RdcInputKind kind;
    char *source; /* untrimmed UTF-8 with a trailing NUL, len is authoritative */
    size_t len;
    RdcLexed lexed;
    RdcParsedRepl parsed;
    RdcDiagnostics diagnostics;
} RdcReplInput;

typedef enum {
    RDC_INPUT_OK, RDC_INPUT_INVALID_ARGUMENT, RDC_INPUT_INVALID_UTF8, RDC_INPUT_NO_MEMORY
} RdcInputStatus;

/* Classify one complete input. No type checking, evaluation or session edits.
 * Pass fresh output storage. OK includes diagnostics. Use the AST only when
 * diagnostics.count is zero and kind is nonempty. EXPR uses parsed.as.stmt.
 * The result owns all storage. Keep it unchanged until rdc_repl_input_free.
 * Failure leaves the result empty. */
RdcInputStatus rdc_repl_input(const char *source, size_t len, RdcReplInput *out);
void rdc_repl_input_free(RdcReplInput *input);

#endif
