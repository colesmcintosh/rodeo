/* Unit tests for the standalone C expression parser. */
#include "../expr.h"

#include <assert.h>
#include <string.h>

static RdcLexed lexed;
static RdcParsedExpr parsed;

static RdcExpr *parse(const char *source, const char *error) {
    rdc_expr_free(&parsed);
    rdc_lex_free(&lexed);
    assert(rdc_lex(source, strlen(source), &lexed) == RDC_LEX_OK);
    assert(!lexed.error_count);
    assert(rdc_parse_expression(&lexed, &parsed) == RDC_PARSE_OK);
    if (error) {
        assert(parsed.error.code.len == strlen(error));
        assert(!memcmp(error, parsed.error.code.data, parsed.error.code.len));
    } else {
        assert(parsed.root && !parsed.error.code.data);
    }
    return parsed.root;
}

static void check_binding(void) {
    RdcExpr *e = parse("a - b - c * -d.f(1)[2]? == 5 < 7 || !x && y", NULL);
    assert(e->as.pair.op->kind == RDC_PIPEPIPE);
    assert(e->as.pair.right->as.pair.op->kind == RDC_AMPAMP);
    e = e->as.pair.left;
    assert(e->as.pair.op->kind == RDC_EQEQ);
    assert(e->as.pair.right->as.pair.op->kind == RDC_LT);
    e = e->as.pair.left;
    assert(e->as.pair.op->kind == RDC_MINUS);
    assert(e->as.pair.left->as.pair.op->kind == RDC_MINUS);
    e = e->as.pair.right;
    assert(e->as.pair.op->kind == RDC_STAR);
    e = e->as.pair.right;
    assert(e->kind == RDC_EXPR_UNARY && e->as.inner->kind == RDC_EXPR_TRY);
    e = e->as.inner->as.inner;
    assert(e->kind == RDC_EXPR_INDEX && e->as.pair.left->kind == RDC_EXPR_CALL);
    assert(e->as.pair.left->as.sequence.base->kind == RDC_EXPR_FIELD);
}

static void check_sequences(void) {
    RdcExpr *e = parse("json.parse<task.Handle<![{str: mod.T}]>>(\n s: \"🐴\", 2ms,\n)?", NULL);
    assert(e->kind == RDC_EXPR_TRY && rdc_range_span(e->range).end.line == 3);
    e = e->as.inner;
    RdcType *t = e->as.sequence.types;
    assert(t->kind == RDC_TYPE_NAMED && t->member && t->children->kind == RDC_TYPE_RESULT);
    t = t->children->children;
    assert(t->kind == RDC_TYPE_LIST && t->children->kind == RDC_TYPE_MAP);
    assert(t->children->children->next->member->as.text.data[0] == 'T');
    RdcArg *a = e->as.sequence.args;
    assert(a->name && !a->next->name && !a->next->next);
    assert(a->value->range.first->as.text.len == 4);
    assert(rdc_range_span(a->value->range).end.column == 8);
    assert(a->next->value->range.first->as.duration.amount == 2);
    e = parse("mod.Row { xs: [1, 2], counts: {\"x\": 3} }", NULL);
    assert(e->kind == RDC_EXPR_STRUCT);
    a = e->as.sequence.args;
    assert(a->value->kind == RDC_EXPR_LIST && a->next->value->kind == RDC_EXPR_MAP);
    assert(a->next->value->as.sequence.args->key->range.first->kind == RDC_STR);
    assert(parse("a < b > (c)", NULL)->kind == RDC_EXPR_CALL);
    assert(parse("a < b > c", NULL)->kind == RDC_EXPR_BINARY);
    assert(parse("a < b == c > (d)", NULL)->as.pair.op->kind == RDC_EQEQ);
    assert(parse("a <\n b > (c)", NULL)->kind == RDC_EXPR_BINARY);
}

static void check_limits(void) {
    RdcParsedExpr empty;
    assert(rdc_parse_expression(&(RdcLexed){0}, &empty) == RDC_PARSE_INVALID_TOKENS);
    rdc_expr_free(&empty);
    assert(!parse("xs[1", "E0152"));
    assert(parsed.error.span.start.column == 5);
    assert(parse("1 2", "E0163")->kind == RDC_EXPR_ATOM);
    assert(!parse("match true {}", "E0163")); /* statement recovery is separate */
    char prefix[257];
    memset(prefix, '!', 255);
    prefix[255] = 'x';
    prefix[256] = 0;
    assert(parse(prefix + 1, NULL));
    assert(!parse(prefix, "E0166"));
    assert(parsed.error.span.start.offset == 255);
    /* Long flat chains must neither use nesting budget nor recurse on free. */
    static char chain[40002];
    for (size_t i = 0; i < sizeof chain - 1; ++i) chain[i] = i % 2 ? '+' : '1';
    RdcExpr *e = parse(chain, NULL);
    assert(rdc_range_span(e->range).end.offset == sizeof chain - 1);
    for (size_t i = 0; i < 20000; ++i) {
        assert(e->kind == RDC_EXPR_BINARY);
        e = e->as.pair.left;
    }
    assert(e->kind == RDC_EXPR_ATOM);
}

int main(void) {
    check_binding();
    check_sequences();
    check_limits();
    rdc_expr_free(&parsed);
    rdc_lex_free(&lexed);
}
