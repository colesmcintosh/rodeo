/* Test-only event driver for sort_parity.py. Its fixtures use standalone
 * sort_by calls and pass each complete program as one command line argument. */
#include "../optimizer_sort.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static const RdcItem *items;

static void sort_call(RdcSortContext *ctx, const RdcExpr *expr) {
    if (expr->kind != RDC_EXPR_CALL) return;
    const RdcExpr *callee = expr->as.sequence.base;
    if (callee->kind != RDC_EXPR_FIELD) return;
    RdcText name = callee->range.last->as.text;
    if (name.len != 7 || memcmp(name.data, "sort_by", 7)) return;
    const RdcExpr *arg = expr->as.sequence.args->value;
    assert(arg->kind == RDC_EXPR_ATOM && arg->range.first->kind == RDC_IDENT);
    name = arg->range.first->as.text;
    for (const RdcItem *f = items; f; f = f->next) {
        if (f->kind != RDC_ITEM_FN || f->name->as.text.len != name.len ||
            memcmp(f->name->as.text.data, name.data, name.len)) continue;
        RdcSortKey key;
        assert(rdc_sort_key(f, &key));
        putchar(rdc_sort_use_cached(ctx, arg, &key) ? 'C' : 'F');
        return;
    }
    assert(0 && "fixture has unresolved callback");
}

static void visit(RdcSortContext *ctx, const RdcStmt *s) {
    for (; s; s = s->next) {
        switch (s->kind) {
            case RDC_STMT_LET: case RDC_STMT_VAR:
                rdc_sort_bind(ctx, s->as.binding.name);
                break;
            case RDC_STMT_EXPR:
                sort_call(ctx, s->as.expr);
                break;
            case RDC_STMT_FOR:
                rdc_sort_bind(ctx, s->as.loop.name);
                visit(ctx, s->as.loop.body->statements);
                break;
            case RDC_STMT_IF: case RDC_STMT_WHILE:
                for (const RdcStmt *c = s; c; c = c->as.control.else_if) {
                    visit(ctx, c->as.control.body->statements);
                    if (c->as.control.otherwise)
                        visit(ctx, c->as.control.otherwise->statements);
                }
                break;
            case RDC_STMT_MATCH:
                for (const RdcMatchArm *a = s->as.match.arms; a; a = a->next) {
                    rdc_sort_bind_payloads(ctx, a->bindings);
                    visit(ctx, a->block ? a->block->statements : a->statement);
                }
                break;
            default:
                break;
        }
    }
}

int main(int argc, char **argv) {
    RdcLexed lexed;
    RdcParsedProgram program;
    assert(argc == 2);
    assert(rdc_lex(argv[1], strlen(argv[1]), &lexed) == RDC_LEX_OK && !lexed.error_count);
    assert(rdc_parse_program(&lexed, &program) == RDC_PARSE_OK && !program.errors);
    items = program.items;
    for (const RdcItem *f = items; f; f = f->next) {
        if (f->kind != RDC_ITEM_FN) continue;
        RdcSortContext ctx = rdc_sort_begin(f);
        visit(&ctx, f->as.function.body->statements);
    }
    rdc_program_free(&program);
    rdc_lex_free(&lexed);
    return fflush(stdout) || ferror(stdout);
}
