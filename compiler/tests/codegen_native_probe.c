/* Read one checked fixture with one return expression per helper function.
 * The only fallback cases in the fixture use literals and boxed operators. */
#include "../codegen_native.h"

#include <assert.h>

/* Link as the caller of the scalar path so we can pass the existing internal
 * float printer without changing the public API of the boxed emitter. */
#include "../codegen.c"

static RdcNativeKind parameter(void *data, RdcText name) {
    for (const RdcField *p = data; p; p = p->next) {
        RdcText id = p->name->as.text;
        if (id.len == name.len && !memcmp(id.data, name.data, name.len))
            return rdc_native_of(p->type);
    }
    return RDC_NATIVE_NONE;
}

static void probe(RdcEmitter *g, const RdcItem *fn) {
    RdcNativeKind ret = rdc_native_of(fn->as.function.ret);
    if (!ret) return; /* skip main */
    RdcNativeContext scope = {.native = parameter, .data = fn->as.function.params};
    RdcScalarContext ctx = {.scope = &scope, .floating = floating};
    const RdcStmt *s = fn->as.function.body->statements;
    assert(s && s->kind == RDC_STMT_RETURN && !s->next);
    RdcCode v = {0};
    RdcNativeKind kind;
    RdcEmitStatus status = rdc_emit_native_scalar(g, &ctx, s->as.expr, &v, &kind);
    bool fallback = status == RDC_EMIT_UNSUPPORTED;
    if (fallback) {
        assert(!scope.data && !kind && !v.len && !g->statements.len);
        assert(rdc_emit_boxed(g, s->as.expr, &v) == RDC_EMIT_OK);
    } else {
        assert(status == RDC_EMIT_OK && kind == ret);
    }
    putchar('@');
    fwrite(fn->name->as.text.data, 1, fn->name->as.text.len, stdout);
    puts(fallback ? " boxed" : " native");
    if (g->statements.len) fwrite(g->statements.data, 1, g->statements.len, stdout);
    printf("    return %s%s%s;\n", v.data, fallback ? "." : "",
           fallback ? rdc_native_field(ret) : "");
    rdc_code_free(&v);
    rdc_code_free(&g->statements);
}

int main(int argc, char **argv) {
    assert(argc == 2);
    RdcLexed l;
    RdcParsedProgram p;
    assert(rdc_lex(argv[1], strlen(argv[1]), &l) == RDC_LEX_OK && !l.error_count);
    assert(rdc_parse_program(&l, &p) == RDC_PARSE_OK && !p.errors);
    RdcEmitter g = {0};
    for (const RdcItem *it = p.items; it; it = it->next) {
        assert(it->kind == RDC_ITEM_FN);
        probe(&g, it);
    }
    rdc_program_free(&p);
    rdc_lex_free(&l);
    return fflush(stdout) || ferror(stdout);
}
