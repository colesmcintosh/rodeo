#ifndef RODEO_COMPILER_SYNTAX_H
#define RODEO_COMPILER_SYNTAX_H

#include "diagnostic.h"
#include "program.h"

typedef struct {
    RdcText file, source;
    RdcLexed lexed;
    RdcParsedProgram program;
    RdcDiagnostics diagnostics;
} RdcSyntax;

typedef enum {
    RDC_SYNTAX_OK, RDC_SYNTAX_INVALID_ARGUMENT, RDC_SYNTAX_INVALID_UTF8,
    RDC_SYNTAX_NO_MEMORY
} RdcSyntaxStatus;

/* Borrow the UTF-8 filename and source through rdc_syntax_free. Use fresh
 * output storage. OK includes recoverable errors, in lexer then parser order,
 * without deduplication. Check diagnostics.count before using the AST for
 * semantic analysis or formatting. Failures leave the output empty. */
RdcSyntaxStatus rdc_parse_syntax(RdcText file, RdcText source, RdcSyntax *out);
void rdc_syntax_free(RdcSyntax *syntax);

#endif
