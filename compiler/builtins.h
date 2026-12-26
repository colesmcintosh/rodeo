#ifndef RODEO_COMPILER_BUILTINS_H
#define RODEO_COMPILER_BUILTINS_H

#include "types.h"

typedef struct {
    RdcText name;
    RdcTy signature; /* RDC_TY_FN */
} RdcBuiltinFn;

typedef struct {
    RdcText name;
    const RdcTy *ty;
} RdcBuiltinField;

typedef struct {
    RdcText name;
    const RdcBuiltinField *fields;
    size_t field_count;
} RdcBuiltinStruct;

/* In declaration order. All names, arrays and types have static lifetime. */
extern const RdcBuiltinFn rdc_builtin_functions[];
extern const size_t rdc_builtin_function_count;
extern const RdcBuiltinStruct rdc_builtin_structs[];
extern const size_t rdc_builtin_struct_count;

#endif
