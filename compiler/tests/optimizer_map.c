#include "../optimizer_map.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void empty(RdcMapUpdate u) {
    assert(!u.map && !u.key && !u.fallback && !u.rhs && !u.op);
}

static RdcTokenKind check(const char *src, bool shadowed, bool probe) {
    RdcLexed lexed;
    RdcParsedExpr parsed;
    assert(rdc_lex(src, strlen(src), &lexed) == RDC_LEX_OK && !lexed.error_count);
    assert(rdc_parse_expression(&lexed, &parsed) == RDC_PARSE_OK && !parsed.error.code.data);
    const RdcExpr *call = parsed.root;
    RdcMapUpdate u;
    RdcTokenKind op = RDC_EOF;
    if (rdc_map_update(call, shadowed, &u)) {
        const RdcArg *set = call->as.sequence.args;
        const RdcExpr *binary = set->next->value;
        assert(u.map == call->as.sequence.base->as.inner);
        assert(u.key == set->value && u.key != binary->as.pair.left->as.sequence.args->value);
        assert(u.fallback == binary->as.pair.left->as.sequence.args->next->value);
        assert(u.rhs == binary->as.pair.right && u.op == binary->as.pair.op);
        op = u.op->kind;
        if (probe) {
            RdcSpan span = u.op->span; /* probe inputs are ASCII */
            fwrite(src + span.start.offset, 1, span.end.offset - span.start.offset, stdout);
        }
        assert(!rdc_map_update(call, true, &u));
    } else if (probe) {
        fputs("fallback", stdout);
    }
    empty(u);
    rdc_expr_free(&parsed);
    rdc_lex_free(&lexed);
    return op;
}

static void operators(void) {
    static const struct {
        const char *op;
        RdcTokenKind kind;
    } cases[] = {
        {"+", RDC_PLUS}, {"-", RDC_MINUS}, {"*", RDC_STAR}, {"/", RDC_SLASH},
        {"%", RDC_PERCENT}, {"==", RDC_EQEQ}, {"!=", RDC_BANGEQ}, {"<", RDC_LT},
        {"<=", RDC_LTEQ}, {">", RDC_GT}, {">=", RDC_GTEQ},
        {"&&", RDC_EOF}, {"||", RDC_EOF}
    };
    const char *rhs[] = {"delta", "1", "0.5", "true", "false"};
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        for (size_t j = 0; j < sizeof rhs / sizeof *rhs; j++) {
            char src[128];
            int n = snprintf(src, sizeof src, "m.set(k, m.get_or(k, seed(m,k)) %s %s)",
                             cases[i].op, rhs[j]);
            assert(n > 0 && (size_t)n < sizeof src);
            assert(check(src, false, false) == cases[i].kind);
        }
    }
}

static void syntax(void) {
    /* Match syntax exactly, including shapes rejected by the checker. */
    const char *misses[] = {
        "x", "set(k, m.get_or(k,0)+1)", "m.SET(k, m.get_or(k,0)+1)", "m.set()",
        "m.set(k)", "m.set(k, m.get_or(k,0)+1, x)", "m.set(k, m.get_or(k,0))",
        "m.set(k, m.get_or(k)+1)", "m.set(k, m.get_or(k,0,x)+1)",
        "m.set(k, m.get(k,0)+1)", "m.set(k, get_or(k,0)+1)", "m.set(k, m[k]+1)",
        "m.set(k, 1+m.get_or(k,0))", "m.set(k, m.get_or(k,0)+1+2)",
        "m.set(k, n.get_or(k,0)+1)", "m.set(j, m.get_or(k,0)+1)",
        "m.set(k, m.get_or(kk,0)+1)", "m.set(k, mm.get_or(k,0)+1)",
        "m.set(1, m.get_or(1,0)+1)", "m.set(key(), m.get_or(key(),0)+1)",
        "make().set(k, make().get_or(k,0)+1)", "r.m.set(k, r.m.get_or(k,0)+1)",
        "m.set(k, m.get_or(k,0)+x.y)", "m.set(k, m.get_or(k,0)+next())",
        "m.set(k, m.get_or(k,0)+x[0])", "m.set(k, m.get_or(k,0)+x?)",
        "m.set(k, m.get_or(k,0)+1ms)", "m.set(k, m.get_or(k,0)+\"str\")",
        "m.set(k, m.get_or(k,0)+-1)", "m.set(k, m.get_or(k,0)+(d))",
        "(m).set(k, m.get_or(k,0)+1)", "m.set(k, (m).get_or(k,0)+1)",
        "m.set((k), m.get_or(k,0)+1)", "m.set(k, m.get_or((k),0)+1)",
        "m.set(k, (m.get_or(k,0))+1)", "m.set(k, (m.get_or(k,0)+1))",
        "env.set(k, env.get_or(k,0)+1)"
    };
    for (size_t i = 0; i < sizeof misses / sizeof *misses; i++)
        assert(check(misses[i], false, false) == RDC_EOF);
    assert(check("env2.set(k, env2.get_or(k,0)+1)", false, false) == RDC_PLUS);
    assert(check("m.set<T>(k, m.get_or<U>(k,0)+1)", false, false) == RDC_PLUS);
    assert(check("m.set(key:k, value:m.get_or(key:k,def:0)+1)", false, false) == RDC_PLUS);
    assert(check("m.set(k, m.get_or(k,0)+1)", true, false) == RDC_EOF);
    RdcMapUpdate u;
    assert(!rdc_map_update(NULL, false, &u));
    empty(u);
}

int main(int argc, char **argv) {
    if (argc == 3) {
        check(argv[1], !strcmp(argv[2], "shadowed"), true);
        return fflush(stdout) || ferror(stdout);
    }
    assert(argc == 1);
    operators();
    syntax();
    return 0;
}
