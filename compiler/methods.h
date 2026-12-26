#ifndef RODEO_COMPILER_METHODS_H
#define RODEO_COMPILER_METHODS_H

#include "types.h"

/* The largest method takes two explicit arguments. */
typedef struct {
    RdcTy params[2];
    size_t count;
    RdcTy ret;
} RdcMethodSig;

/* On success, out holds shallow type copies. Keep the receiver's child
 * nodes, name bytes and parameter arrays alive and immutable while using
 * the signature. The method name is borrowed only during this call.
 * No allocation. No match returns false and leaves out unchanged. */
bool rdc_method_sig(const RdcTy *recv, RdcText name, RdcMethodSig *out);

#endif
