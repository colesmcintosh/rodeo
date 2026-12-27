#include "syntax.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

void rdc_syntax_free(RdcSyntax *syntax) {
    if (!syntax) return;
    free(syntax->diagnostics.items);
    rdc_program_free(&syntax->program);
    rdc_lex_free(&syntax->lexed);
    *syntax = (RdcSyntax){0};
}

/* Only the array is new. The token stream and parser storage own the text. */
static RdcSyntaxStatus collect(RdcSyntax *syntax) {
    size_t count = syntax->lexed.error_count;
    for (const RdcBlockError *e = syntax->program.errors; e; e = e->next) {
        if (count == SIZE_MAX) return RDC_SYNTAX_NO_MEMORY;
        count++;
    }
    if (!count) return RDC_SYNTAX_OK;
    if (count > SIZE_MAX / sizeof(RdcDiagnostic)) return RDC_SYNTAX_NO_MEMORY;
    RdcDiagnostic *items = malloc(count * sizeof *items);
    if (!items) return RDC_SYNTAX_NO_MEMORY;

    size_t i = 0;
    for (; i < syntax->lexed.error_count; i++) {
        const RdcLexError *e = &syntax->lexed.errors[i];
        items[i] = (RdcDiagnostic){
            .file = syntax->file, .span = e->span, .code = {e->code, strlen(e->code)},
            .message = {e->message, e->message_len}, .fix = {e->fix, strlen(e->fix)}
        };
    }
    for (const RdcBlockError *e = syntax->program.errors; e; e = e->next) {
        const RdcExprError *d = &e->diagnostic;
        items[i++] = (RdcDiagnostic){
            .file = syntax->file, .span = d->span, .code = d->code,
            .message = d->message, .fix = d->fix
        };
    }
    syntax->diagnostics = (RdcDiagnostics){items, count};
    return RDC_SYNTAX_OK;
}

RdcSyntaxStatus rdc_parse_syntax(RdcText file, RdcText source, RdcSyntax *out) {
    if (!out) return RDC_SYNTAX_INVALID_ARGUMENT;
    *out = (RdcSyntax){0};
    if ((!file.data && file.len) || (!source.data && source.len))
        return RDC_SYNTAX_INVALID_ARGUMENT;

    RdcSyntax result = {.file = file, .source = source};
    RdcLexStatus lex = rdc_lex(source.data, source.len, &result.lexed);
    if (lex == RDC_LEX_INVALID_UTF8) return RDC_SYNTAX_INVALID_UTF8;
    if (lex != RDC_LEX_OK) return RDC_SYNTAX_NO_MEMORY;

    RdcParseStatus parse = rdc_parse_program(&result.lexed, &result.program);
    RdcSyntaxStatus status = parse == RDC_PARSE_OK ? collect(&result)
        : parse == RDC_PARSE_NO_MEMORY ? RDC_SYNTAX_NO_MEMORY : RDC_SYNTAX_INVALID_ARGUMENT;
    if (status != RDC_SYNTAX_OK) {
        rdc_syntax_free(&result);
        return status;
    }
    *out = result;
    return RDC_SYNTAX_OK;
}
