#ifndef RODEO_COMPILER_OPTIMIZER_MAP_H
#define RODEO_COMPILER_OPTIMIZER_MAP_H

#include "expr.h"

#include <stdbool.h>

typedef struct {
    const RdcExpr *map, *key, *fallback, *rhs;
    const RdcToken *op;
} RdcMapUpdate;

/* Inspect one checked call before emitting arguments. Pass whether the
 * emitter's current locals contain rd_map_update. Success borrows nodes
 * from the input AST. Failure clears out and requires ordinary call handling.
 * No allocation, name resolution, evaluation or code emission. */
bool rdc_map_update(const RdcExpr *call, bool helper_shadowed, RdcMapUpdate *out);

#endif
