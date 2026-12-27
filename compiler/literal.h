#ifndef RODEO_COMPILER_LITERAL_H
#define RODEO_COMPILER_LITERAL_H

#include "fmt.h"
#include "snap.h"
#include "types.h"

typedef enum {
    RDC_LITERAL_OK, RDC_LITERAL_REJECTED, RDC_LITERAL_INVALID,
    RDC_LITERAL_DEPTH, RDC_LITERAL_NO_MEMORY, RDC_LITERAL_NUMBER_ERROR
} RdcLiteralStatus;

/* Borrow a decoded value, an acyclic semantic type and live, clean parser
 * items (NULL for no declarations). Pass fresh output storage. OK returns
 * the literal and REJECTED returns the reference error message. Both own
 * their bytes, including any embedded NUL. Call rdc_formatted_free on either.
 * Other statuses leave out empty. Use the formatter's default C locale.
 * Restore in the session's !void context on the same host. Nonfinite f64
 * values may use f64.parse(...)? after checking the exact result bits. */
RdcLiteralStatus rdc_literal_of(const RdcSnapVal *value, const RdcTy *type,
                                const RdcItem *items, RdcFormatted *out);

#endif
