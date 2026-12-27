#ifndef RODEO_COMPILER_FMT_INTERNAL_H
#define RODEO_COMPILER_FMT_INTERNAL_H

#include "../fmt.h"
#include <stdbool.h>

typedef struct {
    RdcFormatted text;
    size_t cap;
    const RdcExpr **pending;
    size_t count, slots;
    size_t remaining;
    RdcFmtStatus error;
} Fmt;

/* Shared with snapshot literals. Reserve leaves len unchanged. */
bool rdc_fmt_reserve(Fmt *f, size_t len);
bool rdc_fmt_bytes(Fmt *f, const char *data, size_t len);
bool rdc_fmt_integer(Fmt *f, int64_t value);
bool rdc_fmt_floating(Fmt *f, double value);
bool rdc_fmt_quoted(Fmt *f, RdcText text, bool raw_braces);

#endif
