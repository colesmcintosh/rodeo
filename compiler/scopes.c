#include "scopes.h"
#include <stdlib.h>
#include <string.h>

bool rdc_scopes_push(RdcScopes *scopes) {
    if (scopes->depth == SIZE_MAX) return false;
    ++scopes->depth;
    return true;
}

bool rdc_scopes_pop(RdcScopes *scopes) {
    if (!scopes->depth) return false;
    while (scopes->count && scopes->bindings[scopes->count - 1].depth == scopes->depth)
        --scopes->count;
    --scopes->depth;
    return true;
}

static const RdcBinding *find(const RdcScopes *scopes, RdcText name, size_t min_depth) {
    for (size_t i = scopes->count; i; --i) {
        const RdcBinding *binding = &scopes->bindings[i - 1];
        if (binding->depth < min_depth) break;
        if (binding->name.len == name.len &&
            (!name.len || !memcmp(binding->name.data, name.data, name.len)))
            return binding;
    }
    return NULL;
}

const RdcBinding *rdc_scopes_lookup(const RdcScopes *scopes, RdcText name) {
    return find(scopes, name, 0);
}

RdcDeclareStatus rdc_scopes_declare(RdcScopes *scopes, RdcText name,
                                    const RdcTy *ty, bool mutable) {
    if (find(scopes, name, scopes->depth)) return RDC_DECLARE_DUPLICATE;
    if (scopes->count == scopes->capacity) {
        if (scopes->capacity > SIZE_MAX / sizeof(RdcBinding) / 2)
            return RDC_DECLARE_NO_MEMORY;
        size_t next = scopes->capacity ? scopes->capacity * 2 : 8;
        RdcBinding *bindings = realloc(scopes->bindings, next * sizeof *bindings);
        if (!bindings) return RDC_DECLARE_NO_MEMORY;
        scopes->bindings = bindings;
        scopes->capacity = next;
    }
    scopes->bindings[scopes->count++] = (RdcBinding){name, ty, mutable, scopes->depth};
    return RDC_DECLARE_OK;
}

void rdc_scopes_free(RdcScopes *scopes) {
    free(scopes->bindings);
    *scopes = (RdcScopes){0};
}
