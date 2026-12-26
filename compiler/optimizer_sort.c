#include "optimizer_sort.h"

#include <string.h>

static bool ident(const RdcToken *token) {
    return token && token->kind == RDC_IDENT && token->as.text.data && token->as.text.len;
}

static bool named(const RdcToken *token, RdcText name) {
    return ident(token) && name.data &&
           token->as.text.len == name.len && !memcmp(token->as.text.data, name.data, name.len);
}

static bool is_name(const RdcToken *token, const char *name) {
    return named(token, (RdcText){name, strlen(name)});
}

static bool allowed_return(const RdcType *type) {
    if (!type || type->kind != RDC_TYPE_NAMED || type->member) return false;
    /* A floating-point key can be NaN, so its comparison need not be total. */
    const RdcToken *t = type->range.first;
    return is_name(t, "i64") || is_name(t, "bool") ||
           is_name(t, "Duration") || is_name(t, "str");
}

/* Flat binary and field chains can exceed the parser's nesting limit.
 * Only right operands, bounded by precedence and nesting, recurse. */
static bool read_only(const RdcExpr *e, RdcText param) {
    while (e) {
        switch (e->kind) {
            case RDC_EXPR_ATOM:
                if (!e->range.first) return false;
                switch (e->range.first->kind) {
                    case RDC_IDENT: return named(e->range.first, param);
                    case RDC_INT: case RDC_FLOAT: case RDC_TRUE: case RDC_FALSE:
                    case RDC_DURATION: return true;
                    default: return false;
                }
            case RDC_EXPR_FIELD: case RDC_EXPR_GROUP: case RDC_EXPR_UNARY:
                e = e->as.inner;
                break;
            case RDC_EXPR_BINARY:
                if (!read_only(e->as.pair.right, param)) return false;
                e = e->as.pair.left;
                break;
            default:
                return false;
        }
    }
    return false;
}

static bool borrowed_first(const RdcExpr *e) {
    return e->kind == RDC_EXPR_FIELD || e->kind == RDC_EXPR_GROUP ||
           (e->kind == RDC_EXPR_ATOM && e->range.first->kind == RDC_IDENT);
}

typedef enum { FALLBACK, CACHEABLE, NO_MEMORY } Decision;

/* Like the reference, take the first closing brace, then lex and parse the
 * decoded bytes of each part as a separate expression. Escaped braces have
 * already been replaced with markers by the outer lexer. */
static Decision string_key(RdcText text, RdcText param) {
    if (!text.data && text.len) return FALLBACK;
    size_t i = 0;
    while (i < text.len) {
        if (text.data[i++] != '{') continue;
        size_t start = i;
        while (i < text.len && text.data[i] != '}') i++;
        if (i == text.len) return FALLBACK;
        RdcLexed lexed;
        RdcLexStatus lex = rdc_lex(text.data + start, i - start, &lexed);
        if (lex != RDC_LEX_OK) return lex == RDC_LEX_NO_MEMORY ? NO_MEMORY : FALLBACK;
        RdcParsedExpr part;
        RdcParseStatus status = rdc_parse_expression(&lexed, &part);
        bool ok = status == RDC_PARSE_OK && !lexed.error_count && !part.error.code.data &&
                  read_only(part.root, param);
        /* Appending to an initial parameter or field may mutate borrowed
         * storage. The reference also excludes any leading group here. */
        if (ok && start == 1 && i + 1 < text.len && borrowed_first(part.root)) ok = false;
        rdc_expr_free(&part);
        rdc_lex_free(&lexed);
        if (status == RDC_PARSE_NO_MEMORY) return NO_MEMORY;
        if (!ok) return FALLBACK;
        i++;
    }
    return CACHEABLE;
}

bool rdc_sort_key(const RdcItem *fn, RdcSortKey *out) {
    *out = (RdcSortKey){0};
    if (!fn || fn->kind != RDC_ITEM_FN || !ident(fn->name)) return true;
    out->name = fn->name->as.text;
    const RdcField *param = fn->as.function.params;
    const RdcBlock *body = fn->as.function.body;
    if (!param || param->next || !ident(param->name) ||
        !body || !allowed_return(fn->as.function.ret)) return true;
    const RdcStmt *s = body->statements;
    if (!s || s->next || s->kind != RDC_STMT_RETURN || !s->as.expr) return true;

    const RdcExpr *e = s->as.expr;
    RdcText name = param->name->as.text;
    if (e->kind == RDC_EXPR_ATOM && e->range.first && e->range.first->kind == RDC_STR) {
        Decision d = string_key(e->range.first->as.text, name);
        if (d == NO_MEMORY) {
            *out = (RdcSortKey){0};
            return false;
        }
        out->cacheable = d == CACHEABLE;
    } else {
        out->cacheable = read_only(e, name);
    }
    return true;
}

void rdc_sort_bind(RdcSortContext *context, const RdcToken *name) {
    if (is_name(name, "rd_list_sort_by_cached")) context->shadowed = true;
}

void rdc_sort_bind_payloads(RdcSortContext *context, const RdcPayload *bindings) {
    for (const RdcPayload *p = bindings; p; p = p->next) rdc_sort_bind(context, p->name);
}

RdcSortContext rdc_sort_begin(const RdcItem *caller) {
    RdcSortContext context = {0};
    if (!caller || caller->kind != RDC_ITEM_FN) context.shadowed = true;
    else rdc_sort_bind_payloads(&context, caller->as.function.params);
    return context;
}

bool rdc_sort_use_cached(const RdcSortContext *context, const RdcExpr *callback,
                         const RdcSortKey *key) {
    return context && !context->shadowed && key && key->cacheable &&
           callback && callback->kind == RDC_EXPR_ATOM && named(callback->range.first, key->name);
}
