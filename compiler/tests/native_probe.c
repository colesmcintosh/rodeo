/* Test records of ABI, scalar parameter fields and top-level local storage.
 * This probe accepts a single checked source as argv[1]. */
#include "../optimizer_native.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void text(RdcText t) {
    fwrite(t.data, 1, t.len, stdout);
}

static const char *storage(RdcNativeKind kind) {
    return kind == RDC_NATIVE_NONE ? "RdVal" : rdc_native_c_type(kind);
}

static void probe(const RdcItem *fn, const RdcNativeContext *ctx) {
    RdcNativeSig sig;
    assert(rdc_native_signature(fn, &sig) == RDC_NATIVE_OK);
    fputs("fn ", stdout);
    text(fn->name->as.text);
    printf(" %s %d %d", rdc_native_impl_type(&sig), sig.ret_void, sig.ret_result);
    size_t i = 0;
    for (const RdcField *p = fn->as.function.params; p; p = p->next) {
        RdcNativeKind kind = sig.params[i++];
        putchar(' ');
        text(p->name->as.text);
        printf(" %s %s", storage(kind), kind == RDC_NATIVE_NONE ? "-" : rdc_native_field(kind));
    }
    putchar('\n');
    for (const RdcStmt *s = fn->as.function.body->statements; s; s = s->next) {
        if (s->kind != RDC_STMT_LET && s->kind != RDC_STMT_VAR) continue;
        fputs("local ", stdout);
        text(s->as.binding.name->as.text);
        printf(" %s\n", storage(rdc_native_local(ctx, s->as.binding.type)));
    }
    rdc_native_sig_free(&sig);
}

int main(int argc, char **argv) {
    assert(argc == 2 || (argc == 3 && !strcmp(argv[2], "snapshot")));
    RdcNativeContext ctx = {.unbox = argc == 2};
    RdcLexed lexed;
    RdcParsedProgram parsed;
    assert(rdc_lex(argv[1], strlen(argv[1]), &lexed) == RDC_LEX_OK && !lexed.error_count);
    assert(rdc_parse_program(&lexed, &parsed) == RDC_PARSE_OK && !parsed.errors);
    for (const RdcItem *it = parsed.items; it; it = it->next)
        if (it->kind == RDC_ITEM_FN) probe(it, &ctx);
    rdc_program_free(&parsed);
    rdc_lex_free(&lexed);
    return fflush(stdout) || ferror(stdout);
}
