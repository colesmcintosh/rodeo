#ifndef RODEO_COMPILER_DIAGNOSTIC_H
#define RODEO_COMPILER_DIAGNOSTIC_H

#include "lexer.h"

/* Error is the only severity. Fields borrow UTF-8 bytes, including any NUL.
 * For expected and actual, {NULL, 0} means absent and {"", 0} means present.
 * Other fields accept either representation for empty text. */
typedef struct {
    RdcText code, file;
    RdcSpan span;
    RdcText message, expected, actual, fix;
} RdcDiagnostic;

typedef enum {
    RDC_DIAG_OK, RDC_DIAG_INVALID_ARGUMENT, RDC_DIAG_INVALID_UTF8,
    RDC_DIAG_NO_MEMORY
} RdcDiagStatus;

typedef struct {
    RdcDiagnostic *items;
    size_t count;
} RdcDiagnostics;

typedef struct {
    char *data;
    size_t len;
} RdcRendered;

/* All operations take fresh, non-aliasing output storage and leave it empty
 * on failure. NO_MEMORY includes size overflow. Free successful results with
 * free(out.items) or free(out.data). The deduplicated array borrows its text
 * from the original buffers. It keeps the first code/span/message/fix match. */
RdcDiagStatus rdc_dedupe(const RdcDiagnostic *items, size_t count, RdcDiagnostics *out);

/* Both renderers deduplicate first. Output owns its bytes. len excludes the
 * trailing terminator and is authoritative even for human output with NUL. */
RdcDiagStatus rdc_render_human(const RdcDiagnostic *items, size_t count, RdcRendered *out);
RdcDiagStatus rdc_render_json(RdcText file, const RdcDiagnostic *items, size_t count,
                              RdcRendered *out);

#endif
