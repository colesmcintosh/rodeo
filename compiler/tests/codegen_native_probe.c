/* Probe return expressions or, in calls mode, selected scalar assignments. */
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

/* The calls fixture supplies real function signatures. It also supplies
 * the fixed layout of its Row and Point records, as the enclosing emitter
 * would. No user function bodies or ABI wrappers are generated here. */
typedef struct {
    RdcText name;
    RdcNativeSig sig;
} Entry;

static const RdcNativeSig *find_function(void *data, RdcText name) {
    for (const Entry *p = data; p->name.data; p++)
        if (p->name.len == name.len && !memcmp(p->name.data, name.data, name.len))
            return &p->sig;
    return NULL;
}

static RdcNativeKind point_field(void *data, const RdcExpr *base, RdcText member, size_t *offset) {
    (void)data;
    assert(base->kind == RDC_EXPR_ATOM || base->kind == RDC_EXPR_FIELD);
    if (member.len != 1) return RDC_NATIVE_NONE;
    switch (*member.data) {
    case 'x': *offset = 1; return RDC_NATIVE_I64;
    case 'y': *offset = 2; return RDC_NATIVE_F64;
    case 'b': *offset = 3; return RDC_NATIVE_BOOL;
    default: return RDC_NATIVE_NONE;
    }
}

static RdcEmitStatus base_value(void *data, RdcEmitter *g, const RdcExpr *expr, RdcCode *out) {
    (void)data;
    if (expr->kind == RDC_EXPR_FIELD) return literal(out, "row.as.st->fields[0]");
    return rdc_emit_boxed(g, expr, out);
}

static void calls(const RdcItem *items) {
    size_t n = 0;
    for (const RdcItem *p = items; p; p = p->next) if (p->kind == RDC_ITEM_FN) n++;
    Entry *table = calloc(n + 1, sizeof *table);
    assert(table);
    n = 0;
    for (const RdcItem *p = items; p; p = p->next) {
        if (p->kind != RDC_ITEM_FN) continue;
        table[n].name = p->name->as.text;
        assert(rdc_native_signature(p, &table[n].sig) == RDC_NATIVE_OK);
        n++;
    }
    for (const RdcItem *p = items; p; p = p->next) {
        RdcText name = p->name->as.text;
        if (p->kind != RDC_ITEM_FN || name.len < 6 || memcmp(name.data, "probe_", 6)) continue;
        RdcNativeContext scope = {.native = parameter, .data = p->as.function.params};
        RdcScalarContext ctx = {.scope = &scope, .floating = floating, .data = table,
                                .function = find_function, .field = point_field, .boxed = base_value};
        const RdcStmt *s = p->as.function.body->statements;
        assert(s && (s->kind == RDC_STMT_RETURN || s->kind == RDC_STMT_LET));
        bool local = s->kind == RDC_STMT_LET;
        const RdcExpr *expr = local ? s->as.binding.value : s->as.expr;
        RdcEmitter g = {0};
        RdcCode v = {0};
        RdcNativeKind kind;
        RdcEmitStatus status = rdc_emit_native_scalar(&g, &ctx, expr, &v, &kind);
        putchar('@');
        fwrite(name.data, 1, name.len, stdout);
        if (status == RDC_EMIT_UNSUPPORTED) {
            assert(!v.len && !g.tmp && !g.statements.len && !kind);
            puts(" boxed");
        } else {
            assert(status == RDC_EMIT_OK && kind == rdc_native_of(p->as.function.ret));
            puts(" native");
            if (g.statements.len) fwrite(g.statements.data, 1, g.statements.len, stdout);
            if (local) printf("    %s _nv_v = %s;\n", rdc_native_c_type(kind), v.data);
            else printf("    return %s;\n", v.data);
        }
        rdc_code_free(&v);
        rdc_code_free(&g.statements);
    }
    for (size_t i = 0; i < n; i++) rdc_native_sig_free(&table[i].sig);
    free(table);
}

int main(int argc, char **argv) {
    assert(argc == 2 || (argc == 3 && !strcmp(argv[2], "calls")));
    RdcLexed l;
    RdcParsedProgram p;
    assert(rdc_lex(argv[1], strlen(argv[1]), &l) == RDC_LEX_OK && !l.error_count);
    assert(rdc_parse_program(&l, &p) == RDC_PARSE_OK && !p.errors);
    RdcEmitter g = {0};
    if (argc == 3) {
        calls(p.items);
    } else {
        for (const RdcItem *it = p.items; it; it = it->next) {
            assert(it->kind == RDC_ITEM_FN);
            probe(&g, it);
        }
    }
    rdc_program_free(&p);
    rdc_lex_free(&l);
    return fflush(stdout) || ferror(stdout);
}
