#ifndef RODEO_COMPILER_OPTIMIZER_USES_H
#define RODEO_COMPILER_OPTIMIZER_USES_H

#include "block.h"

#include <stdbool.h>

/* Shared, function-wide candidate table. Identifiers borrow source bytes. */
typedef struct {
    RdcText name;
    bool indexed, other, interpolated;
} RdcValueName;

typedef struct {
    RdcValueName *names;
    size_t count;
} RdcValueUses;

/* Internal policy for the two passes. The assignment hook counts its own
 * operands via rdc_count_value_uses and can report allocation failure. */
typedef struct {
    bool (*candidate)(const RdcExpr *initializer);
    bool (*assignment)(RdcValueUses *uses, const RdcStmt *stmt);
    bool skip_bare_iteration;
} RdcUseRules;

bool rdc_collect_uses(const RdcBlock *body, const RdcUseRules *rules, RdcValueUses *out);
void rdc_count_value_uses(RdcValueUses *uses, const RdcExpr *expr);
const RdcValueName *rdc_value_use(const RdcValueUses *uses, RdcText name);
void rdc_value_uses_free(RdcValueUses *uses);

#endif
