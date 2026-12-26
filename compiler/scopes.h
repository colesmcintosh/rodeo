#ifndef RODEO_COMPILER_SCOPES_H
#define RODEO_COMPILER_SCOPES_H

#include "types.h"

typedef struct {
    RdcText name;
    const RdcTy *ty;
    bool mutable;
    size_t depth;
} RdcBinding;

/* Initialize with {0}. Depth zero is the function scope shared by parameters
 * and the body. The active bindings are in declaration order. */
typedef struct {
    RdcBinding *bindings;
    size_t count, capacity, depth;
} RdcScopes;

typedef enum {
    RDC_DECLARE_OK, RDC_DECLARE_DUPLICATE, RDC_DECLARE_NO_MEMORY
} RdcDeclareStatus;

/* Push fails at depth overflow. Pop fails at the root. */
bool rdc_scopes_push(RdcScopes *scopes);
bool rdc_scopes_pop(RdcScopes *scopes);

/* Borrow immutable name bytes and the complete type graph until pop or free.
 * Failure leaves all bindings unchanged. The checker reports E0260 for a
 * duplicate in the current scope. */
RdcDeclareStatus rdc_scopes_declare(RdcScopes *scopes, RdcText name,
                                    const RdcTy *ty, bool mutable);

/* NULL if absent. The returned pointer is valid until the next mutation. */
const RdcBinding *rdc_scopes_lookup(const RdcScopes *scopes, RdcText name);

/* Release only the binding array and reset to an empty function scope. */
void rdc_scopes_free(RdcScopes *scopes);

#endif
