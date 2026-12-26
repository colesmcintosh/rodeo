#ifndef RODEO_COMPILER_PROGRAM_H
#define RODEO_COMPILER_PROGRAM_H

#include "block.h"

typedef struct RdcItem RdcItem;
typedef struct RdcVariant RdcVariant;
/* All named fields, parameters and payloads store a name token and a type.
 * The field or variant span in the reference covers the name alone. */
typedef RdcPayload RdcField;

struct RdcVariant {
    const RdcToken *name;
    RdcField *payload;
    RdcVariant *next;
};

typedef enum {
    RDC_ITEM_STRUCT, RDC_ITEM_ENUM, RDC_ITEM_FN
} RdcItemKind;

struct RdcItem {
    RdcItemKind kind;
    RdcRange range;
    const RdcToken *name;
    RdcItem *next;
    union {
        RdcField *fields;
        RdcVariant *variants;
        struct {
            RdcField *params;
            RdcType *ret;
            RdcBlock *body;
        } function;
    } as;
};

typedef struct {
    RdcItem *items; /* source order, NULL for an empty file */
    RdcBlockError *errors;
    struct RdcBlockStorage *storage;
} RdcParsedProgram;

/* Parse one EOF-terminated token sequence. Keep the source and RdcLexed
 * alive until rdc_program_free. RDC_PARSE_OK includes syntax errors. Check
 * both lexed->error_count and out->errors before using recovered items. */
RdcParseStatus rdc_parse_program(const RdcLexed *lexed, RdcParsedProgram *out);
void rdc_program_free(RdcParsedProgram *out);

#endif
