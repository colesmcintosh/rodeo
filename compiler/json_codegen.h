#ifndef RODEO_COMPILER_JSON_CODEGEN_H
#define RODEO_COMPILER_JSON_CODEGEN_H

#include "program.h"

typedef struct RdcJsonCodegen RdcJsonCodegen;

typedef enum {
    RDC_JSON_OK, RDC_JSON_INVALID_TYPE, RDC_JSON_RECURSIVE_TYPE,
    RDC_JSON_LIMIT, RDC_JSON_NO_MEMORY
} RdcJsonStatus;

typedef struct {
    const char *name;       /* rd_jp_N, taking RdVal and returning a Result */
    const char *descriptor; /* canonical key, including expanded field types */
} RdcJsonParser;

/* One registry per program. The complete item list, tokens and source are
 * borrowed and must stay immutable through free. NULL items means no user
 * declarations. Creation returns NULL on allocation failure. */
RdcJsonCodegen *rdc_json_codegen_new(const RdcItem *items);
void rdc_json_codegen_free(RdcJsonCodegen *g);

/* Request in emission order. A checked type is borrowed for this call only.
 * Output strings are stable until registry destruction. On failure out is
 * empty and prior helpers and ID order are preserved. */
RdcJsonStatus rdc_json_codegen_request(RdcJsonCodegen *g, const RdcType *type,
                                       RdcJsonParser *out);

/* Views are valid until the next request or free. Copy prototypes before
 * function bodies and definitions after them. Neither contains an include. */
RdcText rdc_json_prototypes(const RdcJsonCodegen *g);
RdcText rdc_json_definitions(const RdcJsonCodegen *g);

#endif
