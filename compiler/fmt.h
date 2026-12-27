#ifndef RODEO_COMPILER_FMT_H
#define RODEO_COMPILER_FMT_H

#include "program.h"

typedef enum {
    RDC_FMT_OK, RDC_FMT_INVALID_SOURCE, RDC_FMT_INVALID_AST,
    RDC_FMT_NO_MEMORY, RDC_FMT_NUMBER_ERROR
} RdcFmtStatus;

typedef struct {
    char *data;
    size_t len;
} RdcFormatted;

/* Outputs own their bytes. len excludes a trailing NUL and is authoritative
 * for strings containing NUL. Use fresh output storage. Failures leave it empty.
 * As with the lexer, use the C numeric locale and default rounding mode. */
RdcFmtStatus rdc_format_source(const char *source, size_t len, RdcFormatted *out);

/* These entry points borrow live, unmodified parser trees and their lexer
 * result. Inspect lexer and parser diagnostics before passing a subtree.
 * Formatting an expression or type does not add a newline. */
RdcFmtStatus rdc_format_program(const RdcLexed *lexed, const RdcParsedProgram *program,
                                RdcFormatted *out);
RdcFmtStatus rdc_format_type(const RdcLexed *lexed, const RdcType *type, RdcFormatted *out);
RdcFmtStatus rdc_format_expr(const RdcLexed *lexed, const RdcExpr *expr, RdcFormatted *out);
void rdc_formatted_free(RdcFormatted *out);

#endif
