/* Test-only preorder records for the Rust comparison. Each atom is identified
 * by kind and source span. The lexer test compares decoded token payloads. */
#include "../expr.h"

#include <stdio.h>
#include <string.h>

static void record(RdcSpan s, const char *tag) {
    printf("%zu %zu %zu %zu %zu %zu %s", s.start.offset, s.end.offset, s.start.line,
           s.start.column, s.end.line, s.end.column, tag);
}

static void text(RdcText t) {
    fwrite(t.data, 1, t.len, stdout);
}

static void name(const RdcToken *first, const RdcToken *member) {
    putchar(' ');
    text(first->as.text);
    if (member) {
        putchar('.');
        text(member->as.text);
    }
}

static void types(const RdcType *t) {
    static const char *const tags[] = {"Named", "Result", "ListType", "MapType"};
    for (; t; t = t->next) {
        record(rdc_range_span(t->range), tags[t->kind]);
        if (t->kind == RDC_TYPE_NAMED) name(t->range.first, t->member);
        putchar('\n');
        types(t->children);
    }
}

static int dump(const RdcExpr *e, unsigned depth) {
    /* The test printer is recursive. The parser itself accepts flat chains
     * much longer than this, tested separately without serialization. */
    if (depth > 512) return 2;
    static const char *const atoms[] = {
        [RDC_IDENT] = "Ident", [RDC_INT] = "Int", [RDC_FLOAT] = "Float",
        [RDC_STR] = "Str", [RDC_DURATION] = "Duration", [RDC_TRUE] = "Bool", [RDC_FALSE] = "Bool"
    };
    static const char *const ops[] = {
        [RDC_PLUS] = "Add", [RDC_MINUS] = "Sub", [RDC_STAR] = "Mul",
        [RDC_SLASH] = "Div", [RDC_PERCENT] = "Rem", [RDC_EQEQ] = "Eq",
        [RDC_BANGEQ] = "Ne", [RDC_LT] = "Lt", [RDC_LTEQ] = "Le",
        [RDC_GT] = "Gt", [RDC_GTEQ] = "Ge", [RDC_AMPAMP] = "And", [RDC_PIPEPIPE] = "Or"
    };
    static const char *const tags[] = {
        [RDC_EXPR_GROUP] = "Group", [RDC_EXPR_FIELD] = "Field", [RDC_EXPR_TRY] = "Try",
        [RDC_EXPR_INDEX] = "Index", [RDC_EXPR_CALL] = "Call", [RDC_EXPR_LIST] = "List",
        [RDC_EXPR_MAP] = "Map", [RDC_EXPR_STRUCT] = "Struct"
    };
    const char *tag;
    switch (e->kind) {
        case RDC_EXPR_ATOM: tag = atoms[e->range.first->kind]; break;
        case RDC_EXPR_UNARY: tag = e->range.first->kind == RDC_MINUS ? "Neg" : "Not"; break;
        case RDC_EXPR_BINARY: tag = ops[e->as.pair.op->kind]; break;
        default: tag = tags[e->kind]; break;
    }
    record(rdc_range_span(e->range), tag);
    if (e->kind == RDC_EXPR_FIELD) name(e->range.last, NULL);
    if (e->kind == RDC_EXPR_STRUCT) {
        const RdcExpr *base = e->as.sequence.base;
        name(base->range.first, base->kind == RDC_EXPR_FIELD ? base->range.last : NULL);
    }
    putchar('\n');
    switch (e->kind) {
        case RDC_EXPR_ATOM: return 0;
        case RDC_EXPR_UNARY: case RDC_EXPR_TRY: case RDC_EXPR_GROUP: case RDC_EXPR_FIELD:
            return dump(e->as.inner, depth + 1);
        case RDC_EXPR_INDEX: case RDC_EXPR_BINARY:
            if (dump(e->as.pair.left, depth + 1)) return 2;
            return dump(e->as.pair.right, depth + 1);
        default: break;
    }
    if (e->kind == RDC_EXPR_CALL && dump(e->as.sequence.base, depth + 1)) return 2;
    types(e->as.sequence.types);
    for (const RdcArg *a = e->as.sequence.args; a; a = a->next) {
        if (e->kind == RDC_EXPR_CALL) {
            RdcRange range = a->value->range;
            if (a->name) range.first = a->name;
            record(rdc_range_span(range), "Arg");
            if (a->name) name(a->name, NULL);
            putchar('\n');
        } else if (e->kind == RDC_EXPR_STRUCT) {
            fputs("FieldName", stdout);
            name(a->name, NULL);
            putchar('\n');
        }
        if (a->key && dump(a->key, depth + 1)) return 2;
        if (dump(a->value, depth + 1)) return 2;
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    RdcLexed lexed;
    if (rdc_lex(argv[1], strlen(argv[1]), &lexed) != RDC_LEX_OK) return 2;
    RdcParsedExpr parsed;
    int status = 2;
    if (!lexed.error_count && rdc_parse_expression(&lexed, &parsed) == RDC_PARSE_OK) {
        status = parsed.root ? dump(parsed.root, 0) : 0;
        if (!status && parsed.error.code.data) {
            record(parsed.error.span, parsed.error.code.data);
            putchar('\t');
            text(parsed.error.message);
            putchar('\t');
            text(parsed.error.fix);
            putchar('\n');
            status = 1;
        }
        rdc_expr_free(&parsed);
    }
    rdc_lex_free(&lexed);
    return fflush(stdout) || ferror(stdout) ? 2 : status;
}
