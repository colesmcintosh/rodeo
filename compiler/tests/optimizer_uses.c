#include "../optimizer_uses.h"

#include <assert.h>

static bool candidate(const RdcExpr *expr) {
    return expr != NULL;
}

static bool reject_assignment(RdcValueUses *uses, const RdcStmt *stmt) {
    assert(stmt->kind == RDC_STMT_ASSIGN);
    assert(uses->count == 1 && rdc_value_use(uses, (RdcText){"x", 1}));
    return false;
}

static bool count_assignment(RdcValueUses *uses, const RdcStmt *stmt) {
    rdc_count_value_uses(uses, stmt->as.assign.value);
    return true;
}

int main(void) {
    const char src[] = "{ var x: str = \"abc\"\nx = \"{x}\" }";
    RdcLexed lex;
    RdcParsedBlock parsed;
    assert(rdc_lex(src, sizeof src - 1, &lex) == RDC_LEX_OK && !lex.error_count);
    assert(rdc_parse_block(&lex, &parsed) == RDC_PARSE_OK && !parsed.errors);

    RdcValueUses uses;
    RdcUseRules rules = {.candidate = candidate, .assignment = reject_assignment};
    assert(!rdc_collect_uses(parsed.root, &rules, &uses));
    assert(!uses.names && !uses.count);

    rules.assignment = count_assignment;
    assert(rdc_collect_uses(parsed.root, &rules, &uses));
    const RdcValueName *x = rdc_value_use(&uses, (RdcText){"x", 1});
    assert(x && x->interpolated && !x->indexed && !x->other);
    rdc_value_uses_free(&uses);
    rdc_block_free(&parsed);
    rdc_lex_free(&lex);
}
