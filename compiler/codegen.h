#ifndef RODEO_COMPILER_CODEGEN_H
#define RODEO_COMPILER_CODEGEN_H

#include "expr.h"
#include <stdbool.h>

typedef enum {
    RDC_EMIT_OK, RDC_EMIT_UNSUPPORTED, RDC_EMIT_INVALID_ARGUMENT, RDC_EMIT_NO_MEMORY
} RdcEmitStatus;

/* Zero-initialize. len counts bytes, including any embedded NUL, excluding
 * the terminator. An unused buffer may have data == NULL. */
typedef struct {
    char *data;
    size_t len, capacity;
} RdcCode;

typedef struct {
    RdcCode statements;
    uint32_t tmp;
    /* Optional. Confirm an ordinary function's boxed ABI and arity after
     * name resolution. Leave NULL to decline all user-defined calls. */
    bool (*is_boxed_fn)(const void *context, RdcText name, size_t arity);
    const void *context;
} RdcEmitter;

/* Append borrowed, non-aliasing bytes. On error the previous contents and
 * lengths survive, but storage may have moved. NO_MEMORY includes size and
 * counter overflow. Free each buffer (including statements) with rdc_code_free. */
RdcEmitStatus rdc_code_append(RdcCode *out, RdcText text);
RdcEmitStatus rdc_emit_identifier(RdcCode *out, RdcText name);
RdcEmitStatus rdc_escape_c(RdcCode *out, RdcText decoded); /* no quotes */
void rdc_code_free(RdcCode *out);

/* Append the RdVal expression to value and its prerequisite statements to
 * emitter->statements, preserving both and tmp on failure. Use distinct
 * buffers. Pass a checked tree with boxed local values and resolved call
 * targets (see is_boxed_fn). As for the lexer, keep the C numeric locale. */
RdcEmitStatus rdc_emit_boxed(RdcEmitter *emitter, const RdcExpr *expr, RdcCode *value);

#endif
