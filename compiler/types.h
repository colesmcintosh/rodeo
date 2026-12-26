#ifndef RODEO_COMPILER_TYPES_H
#define RODEO_COMPILER_TYPES_H

#include "lexer.h"
#include <stdbool.h>

typedef enum {
    RDC_TY_I64, RDC_TY_F64, RDC_TY_BOOL, RDC_TY_STR, RDC_TY_VOID,
    RDC_TY_DURATION, RDC_TY_ERROR, RDC_TY_LIST, RDC_TY_MAP, RDC_TY_RESULT,
    RDC_TY_STRUCT, RDC_TY_ENUM, RDC_TY_HANDLE, RDC_TY_FN, RDC_TY_UNKNOWN
} RdcTyKind;

/* Immutable, acyclic types. Keep all borrowed nodes, parameter arrays and
 * name bytes alive and unchanged for as long as the type is in use.
 * Children are required. Empty arrays and empty names may use NULL. */
typedef struct RdcTy RdcTy;
struct RdcTy {
    RdcTyKind kind;
    union {
        const RdcTy *inner; /* list, result, handle */
        struct {
            const RdcTy *key, *value;
        } map;
        RdcText name; /* struct, enum */
        struct {
            const RdcTy *params;
            size_t count;
            const RdcTy *ret;
        } fn;
    } as;
};

bool rdc_ty_equal(const RdcTy *a, const RdcTy *b);
bool rdc_ty_is_numeric(const RdcTy *ty);
bool rdc_ty_is_comparable(const RdcTy *ty);
bool rdc_ty_is_result(const RdcTy *ty);
const RdcTy *rdc_ty_result_inner(const RdcTy *ty);

/* Returns the Display byte count excluding the trailing NUL. Pass NULL, 0
 * to measure. Otherwise supply a disjoint buffer with room for the NUL.
 * Returns SIZE_MAX on invalid input, overflow or insufficient space.
 * Discard the buffer on failure. */
size_t rdc_ty_display(const RdcTy *ty, char *buf, size_t capacity);

#endif
