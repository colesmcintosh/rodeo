#include "expr.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

/* Fixed pages keep child pointers stable. Discarding a partial parse or a
 * long left-associated chain takes no recursive tree walk. */
typedef union {
    RdcExpr expr;
    RdcArg arg;
    RdcType type;
} Cell;

struct RdcExprBlock {
    struct RdcExprBlock *prev;
    size_t used;
    Cell cells[64];
};

typedef struct {
    const RdcToken *at; /* final EOF is a sentinel and is never consumed */
    RdcParsedExpr *out;
    bool oom;
} Parser;

static Cell *allocate(Parser *p) {
    struct RdcExprBlock *b = p->out->blocks;
    if (!b || b->used == sizeof b->cells / sizeof b->cells[0]) {
        struct RdcExprBlock *next = malloc(sizeof *next);
        if (!next) {
            p->oom = true;
            return NULL;
        }
        next->prev = b;
        next->used = 0;
        p->out->blocks = b = next;
    }
    return &b->cells[b->used++];
}

static RdcExpr *node(Parser *p, RdcExprKind kind, const RdcToken *first) {
    Cell *cell = allocate(p);
    if (!cell) return NULL;
    cell->expr = (RdcExpr){.kind = kind, .range = {first, p->at - 1}};
    return &cell->expr;
}

static void report(Parser *p, RdcSpan span, const char *code, const char *msg, const char *fix) {
    p->out->error = (RdcExprError){
        .span = span, .code = {code, strlen(code)},
        .message = {msg, strlen(msg)}, .fix = {fix, strlen(fix)}
    };
}

static bool enter(Parser *p, unsigned depth) {
    if (depth < 256) return true;
    report(p, p->at->span, "E0166", "expression nesting is too deep",
           "reduce nested parentheses, lists, or blocks");
    return false;
}

static bool take(Parser *p, RdcTokenKind kind) {
    if (p->at->kind != kind) return false;
    p->at++;
    return true;
}

static bool expect(Parser *p, RdcTokenKind kind, const char *code, const char *msg) {
    if (take(p, kind)) return true;
    const char *fix = "write an identifier here";
    switch (kind) {
        case RDC_GT: fix = "insert `>`"; break;
        case RDC_COLON: fix = "insert `:`"; break;
        case RDC_RPAREN: fix = "insert `)`"; break;
        case RDC_RBRACKET: fix = "insert `]`"; break;
        case RDC_RBRACE: fix = "insert `}`"; break;
        default: break;
    }
    report(p, p->at->span, code, msg, fix);
    return false;
}

static void newlines(Parser *p) {
    while (take(p, RDC_NEWLINE)) {}
}

static bool comma(Parser *p) {
    newlines(p);
    if (!take(p, RDC_COMMA)) return false;
    newlines(p);
    return true;
}

static RdcType *parse_type(Parser *p, unsigned depth);
static RdcExpr *expression(Parser *p, unsigned depth);

/* The caller consumed '<'. Empty and trailing-comma argument lists are valid. */
static bool type_args(Parser *p, unsigned depth, RdcType **tail, bool call) {
    newlines(p);
    while (p->at->kind != RDC_GT && p->at->kind != RDC_EOF) {
        *tail = parse_type(p, depth);
        if (!*tail) return false;
        tail = &(*tail)->next;
        if (!comma(p)) break;
    }
    if (call) return expect(p, RDC_GT, "E0165", "expected `>` after type arguments");
    return expect(p, RDC_GT, "E0128", "expected `>` to close type arguments");
}

static RdcType *parse_type(Parser *p, unsigned depth) {
    if (!enter(p, depth)) return NULL;
    newlines(p);
    Cell *cell = allocate(p);
    if (!cell) return NULL;
    RdcType *ty = &cell->type;
    *ty = (RdcType){.range.first = p->at};
    if (take(p, RDC_BANG)) {
        ty->kind = RDC_TYPE_RESULT;
        ty->children = parse_type(p, depth + 1);
        if (!ty->children) return NULL;
    } else if (take(p, RDC_LBRACKET)) {
        ty->kind = RDC_TYPE_LIST;
        ty->children = parse_type(p, depth + 1);
        if (!ty->children || !expect(p, RDC_RBRACKET, "E0123", "expected `]` to close list type"))
            return NULL;
    } else if (take(p, RDC_LBRACE)) {
        ty->kind = RDC_TYPE_MAP;
        ty->children = parse_type(p, depth + 1);
        if (!ty->children || !expect(p, RDC_COLON, "E0124", "expected `:` in map type `{K: V}`"))
            return NULL;
        ty->children->next = parse_type(p, depth + 1);
        if (!ty->children->next || !expect(p, RDC_RBRACE, "E0125", "expected `}` to close map type"))
            return NULL;
    } else {
        ty->kind = RDC_TYPE_NAMED;
        if (!expect(p, RDC_IDENT, "E0126", "expected a type name")) return NULL;
        if (take(p, RDC_DOT)) {
            ty->member = p->at;
            if (!expect(p, RDC_IDENT, "E0127", "expected a type name after `.`")) return NULL;
        }
        if (take(p, RDC_LT) && !type_args(p, depth + 1, &ty->children, false)) return NULL;
    }
    ty->range.last = p->at - 1;
    return ty;
}

static bool call_ahead(const RdcToken *lt) {
    /* Match the reference's syntactic lookahead, even for a < b > (c). */
    size_t depth = 1;
    for (const RdcToken *t = lt + 1; ; ++t) {
        switch (t->kind) {
            case RDC_EOF: case RDC_NEWLINE: case RDC_EQEQ: return false;
            case RDC_LT: depth++; break;
            case RDC_GT:
                if (--depth == 0) return t[1].kind == RDC_LPAREN;
                break;
            default: break;
        }
    }
}

static bool struct_ahead(const RdcExpr *base, const RdcToken *brace) {
    if (base->kind != RDC_EXPR_FIELD &&
        !(base->kind == RDC_EXPR_ATOM && base->range.first->kind == RDC_IDENT)) return false;
    const RdcToken *t = brace + 1;
    while (t->kind == RDC_NEWLINE) ++t;
    return t->kind == RDC_IDENT || t->kind == RDC_RBRACE;
}

/* Calls, lists, maps and struct literals share separator and newline rules. */
static RdcExpr *sequence(Parser *p, unsigned depth, RdcExprKind kind,
                         RdcExpr *base, RdcType *types) {
    const RdcToken *first = base ? base->range.first : p->at;
    RdcTokenKind end;
    const char *code, *msg;
    switch (kind) {
        case RDC_EXPR_CALL:
            end = RDC_RPAREN; code = "E0154"; msg = "expected `)` after arguments";
            break;
        case RDC_EXPR_LIST:
            end = RDC_RBRACKET; code = "E0160"; msg = "expected `]` to close list";
            break;
        case RDC_EXPR_MAP:
            end = RDC_RBRACE; code = "E0162"; msg = "expected `}` to close map";
            break;
        default:
            end = RDC_RBRACE; code = "E0158"; msg = "expected `}` to close struct literal";
            break;
    }
    p->at++; /* opening delimiter */
    newlines(p);
    RdcArg *args = NULL, **tail = &args;
    while (p->at->kind != end && p->at->kind != RDC_EOF) {
        Cell *cell = allocate(p);
        if (!cell) return NULL;
        RdcArg *arg = &cell->arg;
        *arg = (RdcArg){0};
        if (kind == RDC_EXPR_STRUCT) {
            arg->name = p->at;
            if (!expect(p, RDC_IDENT, "E0156", "expected a field name in struct literal") ||
                !expect(p, RDC_COLON, "E0157", "expected `:` after struct field name")) return NULL;
        } else if (kind == RDC_EXPR_CALL && p->at->kind == RDC_IDENT && p->at[1].kind == RDC_COLON) {
            arg->name = p->at;
            p->at += 2;
        } else if (kind == RDC_EXPR_MAP) {
            arg->key = expression(p, depth);
            if (!arg->key || !expect(p, RDC_COLON, "E0161", "expected `:` in map literal")) return NULL;
        }
        arg->value = expression(p, depth);
        if (!arg->value) return NULL;
        *tail = arg;
        tail = &arg->next;
        if (!comma(p)) break;
    }
    if (!expect(p, end, code, msg)) return NULL;
    RdcExpr *result = node(p, kind, first);
    if (!result) return NULL;
    result->as.sequence.base = base;
    result->as.sequence.types = types;
    result->as.sequence.args = args;
    return result;
}

static RdcExpr *wrapped(Parser *p, RdcExprKind kind, const RdcToken *first, RdcExpr *inner) {
    RdcExpr *result = node(p, kind, first);
    if (result) result->as.inner = inner;
    return result;
}

static RdcExpr *pair(Parser *p, RdcExprKind kind, RdcExpr *lhs, const RdcToken *op, RdcExpr *rhs) {
    RdcExpr *result = node(p, kind, lhs->range.first);
    if (!result) return NULL;
    result->as.pair.left = lhs;
    result->as.pair.op = op;
    result->as.pair.right = rhs;
    return result;
}

static RdcExpr *primary(Parser *p, unsigned depth) {
    newlines(p);
    const RdcToken *first = p->at;
    switch (first->kind) {
        case RDC_IDENT: case RDC_INT: case RDC_FLOAT: case RDC_STR:
        case RDC_DURATION: case RDC_TRUE: case RDC_FALSE:
            p->at++;
            return node(p, RDC_EXPR_ATOM, first);
        case RDC_LPAREN: {
            p->at++;
            RdcExpr *inner = expression(p, depth);
            if (!inner || !expect(p, RDC_RPAREN, "E0159", "expected `)`")) return NULL;
            return wrapped(p, RDC_EXPR_GROUP, first, inner);
        }
        case RDC_LBRACKET: return sequence(p, depth, RDC_EXPR_LIST, NULL, NULL);
        case RDC_LBRACE: return sequence(p, depth, RDC_EXPR_MAP, NULL, NULL);
        case RDC_MATCH:
            /* Full recovery needs the statement parser. */
            report(p, first->span, "E0163", "`match` is a statement, not an expression",
                   "declare a typed mutable binding (e.g. `var n: i64 = 0`) before a standalone "
                   "match, then assign to it in each arm");
            return NULL;
        default:
            report(p, first->span, "E0163", "expected an expression",
                   "write a literal, name, call, list, map, or struct literal");
            return NULL;
    }
}

static RdcExpr *postfix(Parser *p, unsigned depth) {
    RdcExpr *base = primary(p, depth);
    while (base) {
        const RdcToken *op = p->at;
        if (op->kind == RDC_LPAREN) {
            base = sequence(p, depth, RDC_EXPR_CALL, base, NULL);
        } else if (op->kind == RDC_LT && call_ahead(op)) {
            p->at++;
            RdcType *types = NULL;
            if (!type_args(p, depth, &types, true)) return NULL;
            if (p->at->kind != RDC_LPAREN) {
                report(p, p->at->span, "E0150", "type arguments must be followed by a call",
                       "write `name<Type>(...)`");
                return NULL;
            }
            base = sequence(p, depth, RDC_EXPR_CALL, base, types);
        } else if (take(p, RDC_DOT)) {
            if (!expect(p, RDC_IDENT, "E0151", "expected a field or method name after `.`"))
                return NULL;
            base = wrapped(p, RDC_EXPR_FIELD, base->range.first, base);
        } else if (take(p, RDC_LBRACKET)) {
            RdcExpr *index = expression(p, depth);
            if (!index || !expect(p, RDC_RBRACKET, "E0152", "expected `]` after index")) return NULL;
            base = pair(p, RDC_EXPR_INDEX, base, op, index);
        } else if (take(p, RDC_QUESTION)) {
            base = wrapped(p, RDC_EXPR_TRY, base->range.first, base);
        } else if (op->kind == RDC_LBRACE && struct_ahead(base, op)) {
            if (base->kind == RDC_EXPR_FIELD &&
                (base->as.inner->kind != RDC_EXPR_ATOM ||
                 base->as.inner->range.first->kind != RDC_IDENT)) {
                report(p, rdc_range_span(base->range), "E0155", "struct literal needs a type name",
                       "write `Type { field: value }`");
                return NULL;
            }
            base = sequence(p, depth, RDC_EXPR_STRUCT, base, NULL);
        } else {
            break;
        }
    }
    return base;
}

static RdcExpr *unary(Parser *p, unsigned depth) {
    if (!enter(p, depth)) return NULL;
    const RdcToken *op = p->at;
    if (take(p, RDC_MINUS) || take(p, RDC_BANG)) {
        RdcExpr *inner = unary(p, depth + 1);
        return inner ? wrapped(p, RDC_EXPR_UNARY, op, inner) : NULL;
    }
    return postfix(p, depth + 1);
}

static int precedence(RdcTokenKind kind) {
    switch (kind) {
        case RDC_PIPEPIPE: return 1;
        case RDC_AMPAMP: return 2;
        case RDC_EQEQ: case RDC_BANGEQ: return 3;
        case RDC_LT: case RDC_LTEQ: case RDC_GT: case RDC_GTEQ: return 4;
        case RDC_PLUS: case RDC_MINUS: return 5;
        case RDC_STAR: case RDC_SLASH: case RDC_PERCENT: return 6;
        default: return 0;
    }
}

static RdcExpr *binary(Parser *p, unsigned depth, int min) {
    RdcExpr *lhs = unary(p, depth);
    while (lhs) {
        int power = precedence(p->at->kind);
        if (power < min) break;
        const RdcToken *op = p->at++;
        newlines(p);
        /* All infix operators associate left. Binding power recursion does
         * not contribute to the reference parser's nesting count. */
        RdcExpr *rhs = binary(p, depth, power + 1);
        if (!rhs) return NULL;
        lhs = pair(p, RDC_EXPR_BINARY, lhs, op, rhs);
    }
    return lhs;
}

static RdcExpr *expression(Parser *p, unsigned depth) {
    return enter(p, depth) ? binary(p, depth + 1, 1) : NULL;
}

RdcParseStatus rdc_parse_expression(const RdcLexed *lexed, RdcParsedExpr *out) {
    *out = (RdcParsedExpr){0};
    if (!lexed->token_count || !lexed->tokens ||
        lexed->tokens[lexed->token_count - 1].kind != RDC_EOF) return RDC_PARSE_INVALID_TOKENS;
    Parser p = {.at = lexed->tokens, .out = out};
    out->root = expression(&p, 0);
    if (p.oom) {
        rdc_expr_free(out);
        return RDC_PARSE_NO_MEMORY;
    }
    if (out->root && p.at->kind != RDC_EOF && p.at->kind != RDC_NEWLINE) {
        report(&p, p.at->span, "E0163", "expected the end of the interpolation expression",
               "use a single expression inside `{...}`");
    }
    return RDC_PARSE_OK;
}

void rdc_expr_free(RdcParsedExpr *out) {
    while (out->blocks) {
        struct RdcExprBlock *prev = out->blocks->prev;
        free(out->blocks);
        out->blocks = prev;
    }
    *out = (RdcParsedExpr){0};
}
