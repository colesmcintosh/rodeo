#include "internal/fmt.h"

#include <float.h>
#include <inttypes.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(FLT_RADIX == 2 && DBL_MANT_DIG == 53 && DBL_MIN_EXP == -1021 &&
               DBL_MAX_EXP == 1024, "Rodeo f64 requires binary64 double");

static bool fail(Fmt *f, RdcFmtStatus status) {
    f->error = status;
    return false;
}

/* A parser tree has at most one expression, one statement wrapper and one
 * list entry per token. Bound traversal even for a malformed linked list. */
static bool visit(Fmt *f) {
    if (!f->remaining) return false;
    f->remaining--;
    return true;
}

bool rdc_fmt_reserve(Fmt *f, size_t len) {
    if (len >= SIZE_MAX - f->text.len) return fail(f, RDC_FMT_NO_MEMORY);
    size_t needed = f->text.len + len + 1;
    if (needed > f->cap) {
        size_t cap = f->cap ? f->cap : 256;
        while (cap < needed) cap = cap > SIZE_MAX / 2 ? needed : cap * 2;
        char *next = realloc(f->text.data, cap);
        if (!next) return fail(f, RDC_FMT_NO_MEMORY);
        f->text.data = next;
        f->cap = cap;
    }
    return true;
}

bool rdc_fmt_bytes(Fmt *f, const char *data, size_t len) {
    if (!len) return true;
    if (!data || !rdc_fmt_reserve(f, len)) return false;
    memcpy(f->text.data + f->text.len, data, len);
    f->text.len += len;
    f->text.data[f->text.len] = '\0';
    return true;
}

static inline bool put(Fmt *f, const char *s) {
    return rdc_fmt_bytes(f, s, strlen(s));
}

static bool ident(Fmt *f, const RdcToken *t) {
    return t && t->kind == RDC_IDENT && t->as.text.len &&
           rdc_fmt_bytes(f, t->as.text.data, t->as.text.len);
}

bool rdc_fmt_integer(Fmt *f, int64_t value) {
    char buf[32];
    int n = snprintf(buf, sizeof buf, "%" PRId64, value);
    if (n < 0 || (size_t)n >= sizeof buf) return fail(f, RDC_FMT_NUMBER_ERROR);
    return rdc_fmt_bytes(f, buf, (size_t)n);
}

static bool decimal(Fmt *f, uint64_t coefficient, int power) {
    /* The language has no exponent notation. Keep .0 on integral floats. */
    while (coefficient % 10 == 0) {
        coefficient /= 10;
        power++;
    }
    char digits[32];
    int n = snprintf(digits, sizeof digits, "%" PRIu64, coefficient);
    if (n <= 0 || (size_t)n >= sizeof digits) return fail(f, RDC_FMT_NUMBER_ERROR);
    if (power >= 0) {
        if (!put(f, digits)) return false;
        for (int i = 0; i < power; i++) if (!put(f, "0")) return false;
        return put(f, ".0");
    }
    int point = n + power;
    if (point > 0) {
        return rdc_fmt_bytes(f, digits, (size_t)point) && put(f, ".") && put(f, digits + point);
    }
    if (!put(f, "0.")) return false;
    for (int i = point; i < 0; i++) if (!put(f, "0")) return false;
    return put(f, digits);
}

bool rdc_fmt_floating(Fmt *f, double value) {
    if (isnan(value)) return false;
    if (signbit(value)) {
        if (!put(f, "-")) return false;
        value = -value;
    }
    if (value == 0) return put(f, "0.0");
    if (isinf(value)) return false; /* only the token retains its decimal */

    /* Binary64 has at most 767 significant decimal digits (a 53-bit
     * significand times at most 5^1074). Start from the exact expansion
     * to avoid rounding twice and to round decimal ties upward like Rust. */
    char exact[800];
    int n = snprintf(exact, sizeof exact, "%.767e", value);
    if (n < 19 || (size_t)n >= sizeof exact || exact[1] != '.')
        return fail(f, RDC_FMT_NUMBER_ERROR);
    const char *power = strchr(exact, 'e');
    if (!power || power < exact + 19) return fail(f, RDC_FMT_NUMBER_ERROR);
    int exponent = (int)strtol(power + 1, NULL, 10);
    uint64_t lower = (uint64_t)(exact[0] - '0');
    for (int i = 0; i < 17; i++) {
        /* Try both neighbors: powers of two can have asymmetric intervals. */
        unsigned up = exact[i + 2] >= '5' ? 1u : 0u;
        for (unsigned k = 0; k < 2; k++) {
            uint64_t candidate = lower + (up ^ k);
            char trial[40];
            n = snprintf(trial, sizeof trial, "%" PRIu64 "e%d", candidate, exponent - i);
            if (n < 0 || (size_t)n >= sizeof trial) return fail(f, RDC_FMT_NUMBER_ERROR);
            if (strtod(trial, NULL) == value) return decimal(f, candidate, exponent - i);
        }
        lower = lower * 10 + (uint64_t)(exact[i + 2] - '0');
    }
    return fail(f, RDC_FMT_NUMBER_ERROR);
}

bool rdc_fmt_quoted(Fmt *f, RdcText s, bool raw_braces) {
    if ((!s.data && s.len) || !put(f, "\"")) return false;
    size_t start = 0;
    for (size_t i = 0; i < s.len; i++) {
        const char *escape;
        /* Lexer tokens encode escaped braces as 1 and 2. Snapshots hold
         * raw strings, including literal braces and ordinary control bytes. */
        char ch = s.data[i];
        if (raw_braces && (ch == 1 || ch == 2)) continue;
        if (raw_braces && ch == '{') ch = 1;
        if (raw_braces && ch == '}') ch = 2;
        switch (ch) {
            case '\\': escape = "\\\\"; break;
            case '"': escape = "\\\""; break;
            case '\n': escape = "\\n"; break;
            case '\r': escape = "\\r"; break;
            case '\t': escape = "\\t"; break;
            case 1: escape = "\\{"; break;
            case 2: escape = "\\}"; break;
            default: continue;
        }
        if (!rdc_fmt_bytes(f, s.data + start, i - start) || !put(f, escape)) return false;
        start = i + 1;
    }
    if (start < s.len && !rdc_fmt_bytes(f, s.data + start, s.len - start)) return false;
    return put(f, "\"");
}

static bool atom(Fmt *f, const RdcToken *t) {
    if (t && t->kind == RDC_FLOAT && isinf(t->as.floating))
        return t->as.spelling && put(f, t->as.spelling);
    if (!t) return false;
    switch (t->kind) {
        case RDC_IDENT: return ident(f, t);
        case RDC_INT: return rdc_fmt_integer(f, t->as.integer);
        case RDC_FLOAT: return rdc_fmt_floating(f, t->as.floating);
        case RDC_TRUE: return put(f, "true");
        case RDC_FALSE: return put(f, "false");
        case RDC_STR: return rdc_fmt_quoted(f, t->as.text, false);
        case RDC_DURATION: {
            static const char *const units[] = {"ms", "s", "m", "h"};
            unsigned unit = (unsigned)t->as.duration.unit;
            return unit < sizeof units / sizeof units[0] &&
                   rdc_fmt_integer(f, t->as.duration.amount) && put(f, units[unit]);
        }
        default: return false;
    }
}

static bool type(Fmt *f, const RdcType *t, unsigned depth);

static bool generics(Fmt *f, const RdcType *t, unsigned depth) {
    if (!t) return true;
    if (!put(f, "<")) return false;
    for (; t; t = t->next) {
        if (!type(f, t, depth)) return false;
        if (t->next && !put(f, ", ")) return false;
    }
    return put(f, ">");
}

static bool type(Fmt *f, const RdcType *t, unsigned depth) {
    if (!t || depth >= 256 || !visit(f)) return false;
    const RdcType *inner = t->children;
    switch (t->kind) {
        case RDC_TYPE_NAMED:
            return ident(f, t->range.first) &&
                   (!t->member || (put(f, ".") && ident(f, t->member))) &&
                   generics(f, inner, depth + 1);
        case RDC_TYPE_RESULT:
            return inner && !inner->next && put(f, "!") && type(f, inner, depth + 1);
        case RDC_TYPE_LIST:
            return inner && !inner->next && put(f, "[") && type(f, inner, depth + 1) && put(f, "]");
        case RDC_TYPE_MAP:
            return inner && inner->next && !inner->next->next && put(f, "{") &&
                   type(f, inner, depth + 1) && put(f, ": ") &&
                   type(f, inner->next, depth + 1) && put(f, "}");
        default: return false;
    }
}

static bool expr(Fmt *f, const RdcExpr *e, unsigned depth);

static bool sequence(Fmt *f, const RdcExpr *e, unsigned depth) {
    const char *open, *close;
    switch (e->kind) {
        case RDC_EXPR_CALL:
            if (!generics(f, e->as.sequence.types, 0)) return false;
            open = "("; close = ")";
            break;
        case RDC_EXPR_LIST: open = "["; close = "]"; break;
        case RDC_EXPR_MAP: open = "{"; close = "}"; break;
        case RDC_EXPR_STRUCT: open = " { "; close = " }"; break;
        default: return false;
    }
    if (!put(f, open)) return false;
    for (const RdcArg *a = e->as.sequence.args; a; a = a->next) {
        if (!visit(f)) return false;
        if (e->kind == RDC_EXPR_MAP) {
            if (!expr(f, a->key, depth) || !put(f, ": ")) return false;
        } else if (e->kind == RDC_EXPR_STRUCT || (e->kind == RDC_EXPR_CALL && a->name)) {
            if (!ident(f, a->name) || !put(f, ": ")) return false;
        }
        if (!expr(f, a->value, depth)) return false;
        if (a->next && !put(f, ", ")) return false;
    }
    return put(f, close);
}

static bool binary_op(Fmt *f, const RdcToken *op) {
    static const char *const ops[] = {
        [RDC_PLUS] = " + ", [RDC_MINUS] = " - ", [RDC_STAR] = " * ",
        [RDC_SLASH] = " / ", [RDC_PERCENT] = " % ", [RDC_EQEQ] = " == ",
        [RDC_BANGEQ] = " != ", [RDC_LT] = " < ", [RDC_LTEQ] = " <= ",
        [RDC_GT] = " > ", [RDC_GTEQ] = " >= ", [RDC_AMPAMP] = " && ", [RDC_PIPEPIPE] = " || "
    };
    return op && (unsigned)op->kind < sizeof ops / sizeof ops[0] && ops[op->kind] &&
           put(f, ops[op->kind]);
}

static bool push(Fmt *f, const RdcExpr *e) {
    if (f->count == f->slots) {
        if (f->slots > SIZE_MAX / 2 / sizeof *f->pending) return fail(f, RDC_FMT_NO_MEMORY);
        size_t slots = f->slots ? f->slots * 2 : 32;
        const RdcExpr **next = realloc(f->pending, slots * sizeof *next);
        if (!next) return fail(f, RDC_FMT_NO_MEMORY);
        f->pending = next;
        f->slots = slots;
    }
    f->pending[f->count++] = e;
    return true;
}

/* Flat infix and postfix chains do not consume parser nesting. Walk their
 * left operands iteratively, then emit the pending suffixes inside out.
 * A recursive right operand increases precedence (six levels) or enters
 * a nested expression (at most 127 levels in a parser-produced tree). */
static bool expr(Fmt *f, const RdcExpr *e, unsigned depth) {
    if (depth > 1024) return false;
    size_t mark = f->count;
    for (;;) {
        if (!e || !visit(f)) return false;
        if (e->kind == RDC_EXPR_ATOM) {
            if (!atom(f, e->range.first)) return false;
            break;
        }
        if (e->kind == RDC_EXPR_LIST || e->kind == RDC_EXPR_MAP) {
            if (!sequence(f, e, depth + 1)) return false;
            break;
        }
        if (e->kind == RDC_EXPR_UNARY) {
            const RdcToken *op = e->range.first;
            if (!op || (op->kind != RDC_MINUS && op->kind != RDC_BANG)) return false;
            if (!put(f, op->kind == RDC_MINUS ? "-" : "!")) return false;
            e = e->as.inner;
            continue;
        }
        if (!push(f, e)) return false;
        switch (e->kind) {
            case RDC_EXPR_GROUP:
                if (!put(f, "(")) return false;
                e = e->as.inner;
                break;
            case RDC_EXPR_FIELD: case RDC_EXPR_TRY: e = e->as.inner; break;
            case RDC_EXPR_BINARY: case RDC_EXPR_INDEX: e = e->as.pair.left; break;
            case RDC_EXPR_CALL: case RDC_EXPR_STRUCT: e = e->as.sequence.base; break;
            default: return false;
        }
    }
    while (f->count > mark) {
        e = f->pending[--f->count];
        switch (e->kind) {
            case RDC_EXPR_GROUP:
                if (!put(f, ")")) return false;
                break;
            case RDC_EXPR_FIELD:
                if (!put(f, ".") || !ident(f, e->range.last)) return false;
                break;
            case RDC_EXPR_TRY:
                if (!put(f, "?")) return false;
                break;
            case RDC_EXPR_BINARY:
                if (!binary_op(f, e->as.pair.op) || !expr(f, e->as.pair.right, depth + 1)) return false;
                break;
            case RDC_EXPR_INDEX:
                if (!put(f, "[") || !expr(f, e->as.pair.right, depth + 1) || !put(f, "]")) return false;
                break;
            case RDC_EXPR_CALL: case RDC_EXPR_STRUCT:
                if (!sequence(f, e, depth + 1)) return false;
                break;
            default: return false;
        }
    }
    return true;
}

static bool binding(Fmt *f, const RdcToken *name, const RdcType *ty) {
    return ident(f, name) && put(f, ": ") && type(f, ty, 0);
}

static bool fields(Fmt *f, const RdcField *field) {
    for (; field; field = field->next) {
        if (!visit(f) || !binding(f, field->name, field->type)) return false;
        if (field->next && !put(f, ", ")) return false;
    }
    return true;
}

static bool variant(Fmt *f, const RdcToken *name, const RdcField *payload) {
    return ident(f, name) && (!payload || (put(f, "(") && fields(f, payload) && put(f, ")")));
}

static bool indent(Fmt *f, unsigned level) {
    for (unsigned i = 0; i < level; i++) if (!put(f, "    ")) return false;
    return true;
}

static bool statement(Fmt *f, const RdcStmt *s, unsigned level, unsigned depth);

/* Includes braces, excludes the final newline so an else can follow. */
static bool block(Fmt *f, const RdcBlock *body, unsigned level, unsigned depth) {
    if (!body || depth >= 256 || !put(f, "{\n")) return false;
    for (const RdcStmt *s = body->statements; s; s = s->next) {
        if (!statement(f, s, level + 1, depth + 1)) return false;
    }
    return indent(f, level) && put(f, "}");
}

static bool pattern(Fmt *f, const RdcMatchArm *arm) {
    const RdcToken *token = arm->pattern.first;
    switch (arm->kind) {
        case RDC_PATTERN_WILDCARD: return put(f, "_");
        case RDC_PATTERN_BOOL:
            return token && (token->kind == RDC_TRUE || token->kind == RDC_FALSE) && atom(f, token);
        case RDC_PATTERN_VARIANT: return variant(f, token, arm->bindings);
        default: return false;
    }
}

static bool match(Fmt *f, const RdcStmt *s, unsigned level, unsigned depth) {
    if (!put(f, "match ") || !expr(f, s->as.match.value, 0) || !put(f, " {\n")) return false;
    for (const RdcMatchArm *a = s->as.match.arms; a; a = a->next) {
        if (!visit(f) || !indent(f, level + 1) || !pattern(f, a) || !put(f, " => ")) return false;
        if (a->block) {
            if (a->statement || !block(f, a->block, level + 1, depth) || !put(f, "\n")) return false;
        } else {
            const RdcStmt *arm = a->statement;
            if (!arm || (arm->kind != RDC_STMT_RETURN && arm->kind != RDC_STMT_ASSIGN &&
                         arm->kind != RDC_STMT_EXPR)) return false;
            if (!statement(f, arm, 0, depth)) return false;
        }
    }
    return indent(f, level) && put(f, "}");
}

static bool statement(Fmt *f, const RdcStmt *s, unsigned level, unsigned depth) {
    if (!s || !visit(f) || !indent(f, level)) return false;
    switch (s->kind) {
        case RDC_STMT_LET: case RDC_STMT_VAR:
            if (!put(f, s->kind == RDC_STMT_VAR ? "var " : "let ") ||
                !binding(f, s->as.binding.name, s->as.binding.type) ||
                !put(f, " = ") || !expr(f, s->as.binding.value, 0)) return false;
            break;
        case RDC_STMT_ASSIGN:
            if (!expr(f, s->as.assign.target, 0) || !put(f, " = ") ||
                !expr(f, s->as.assign.value, 0)) return false;
            break;
        case RDC_STMT_RETURN:
            if (!put(f, "return")) return false;
            if (s->as.expr && (!put(f, " ") || !expr(f, s->as.expr, 0))) return false;
            break;
        case RDC_STMT_BREAK: return put(f, "break\n");
        case RDC_STMT_CONTINUE: return put(f, "continue\n");
        case RDC_STMT_EXPR:
            if (!expr(f, s->as.expr, 0)) return false;
            break;
        case RDC_STMT_IF:
            for (;;) {
                if (!put(f, "if ") || !expr(f, s->as.control.condition, 0) ||
                    !put(f, " ") || !block(f, s->as.control.body, level, depth)) return false;
                if (!s->as.control.else_if) break;
                if (s->as.control.otherwise || !put(f, " else ")) return false;
                s = s->as.control.else_if;
                if (!visit(f) || s->kind != RDC_STMT_IF) return false;
                level = 0; /* fmt.rs formats the nested statement at indent zero */
            }
            if (s->as.control.otherwise && (!put(f, " else ") ||
                !block(f, s->as.control.otherwise, level, depth))) return false;
            break;
        case RDC_STMT_WHILE:
            if (!put(f, "while ") || !expr(f, s->as.control.condition, 0) || !put(f, " ") ||
                !block(f, s->as.control.body, level, depth)) return false;
            break;
        case RDC_STMT_FOR:
            if (!put(f, "for ") || !binding(f, s->as.loop.name, s->as.loop.type) ||
                !put(f, " in ") || !expr(f, s->as.loop.iter, 0)) return false;
            if (s->as.loop.end && (!put(f, "..") || !expr(f, s->as.loop.end, 0))) return false;
            if (s->as.loop.filter && (!put(f, " where ") || !expr(f, s->as.loop.filter, 0))) return false;
            if (!put(f, " ") || !block(f, s->as.loop.body, level, depth)) return false;
            break;
        case RDC_STMT_MATCH:
            if (!match(f, s, level, depth)) return false;
            break;
        default: return false;
    }
    return put(f, "\n");
}

static bool item(Fmt *f, const RdcItem *it) {
    switch (it->kind) {
        case RDC_ITEM_STRUCT:
            if (!put(f, "struct ") || !ident(f, it->name) || !put(f, " {")) return false;
            if (it->as.fields && (!put(f, " ") || !fields(f, it->as.fields) || !put(f, " ")))
                return false;
            return put(f, "}\n");
        case RDC_ITEM_ENUM:
            if (!put(f, "enum ") || !ident(f, it->name) || !put(f, " {")) return false;
            for (const RdcVariant *v = it->as.variants; v; v = v->next) {
                if (!visit(f) || !put(f, " ") || !variant(f, v->name, v->payload)) return false;
                if (v->next && !put(f, ",")) return false;
            }
            return put(f, it->as.variants ? " }\n" : "}\n");
        case RDC_ITEM_FN:
            return put(f, "fn ") && ident(f, it->name) && put(f, "(") &&
                   fields(f, it->as.function.params) && put(f, ") -> ") &&
                   type(f, it->as.function.ret, 0) && put(f, " ") &&
                   block(f, it->as.function.body, 0, 0) && put(f, "\n");
        default: return false;
    }
}

static RdcFmtStatus begin(const RdcLexed *lexed, RdcFormatted *out, Fmt *f) {
    if (!out) return RDC_FMT_INVALID_AST;
    *out = (RdcFormatted){0};
    if (!lexed || !lexed->tokens || !lexed->token_count ||
        lexed->tokens[lexed->token_count - 1].kind != RDC_EOF) return RDC_FMT_INVALID_AST;
    if (lexed->error_count) return RDC_FMT_INVALID_SOURCE;
    if (lexed->token_count > SIZE_MAX / 4) return RDC_FMT_NO_MEMORY;
    *f = (Fmt){.error = RDC_FMT_INVALID_AST, .remaining = 4 * lexed->token_count};
    return RDC_FMT_OK;
}

static RdcFmtStatus finish(Fmt *f, RdcFormatted *out, bool ok) {
    free(f->pending);
    if (!ok) {
        free(f->text.data);
        return f->error;
    }
    *out = f->text;
    return RDC_FMT_OK;
}

RdcFmtStatus rdc_format_type(const RdcLexed *lexed, const RdcType *t, RdcFormatted *out) {
    Fmt f;
    RdcFmtStatus status = begin(lexed, out, &f);
    if (status != RDC_FMT_OK) return status;
    return finish(&f, out, type(&f, t, 0));
}

RdcFmtStatus rdc_format_expr(const RdcLexed *lexed, const RdcExpr *e, RdcFormatted *out) {
    Fmt f;
    RdcFmtStatus status = begin(lexed, out, &f);
    if (status != RDC_FMT_OK) return status;
    return finish(&f, out, expr(&f, e, 0));
}

RdcFmtStatus rdc_format_program(const RdcLexed *lexed, const RdcParsedProgram *program,
                                RdcFormatted *out) {
    Fmt f;
    RdcFmtStatus status = begin(lexed, out, &f);
    if (status != RDC_FMT_OK) return status;
    if (!program || !program->storage) return RDC_FMT_INVALID_AST;
    if (program->errors) return RDC_FMT_INVALID_SOURCE;
    if (!program->items) return finish(&f, out, put(&f, "\n"));
    for (const RdcItem *it = program->items; it; it = it->next) {
        if (!visit(&f) || !item(&f, it) || (it->next && !put(&f, "\n")))
            return finish(&f, out, false);
    }
    return finish(&f, out, true);
}

RdcFmtStatus rdc_format_source(const char *source, size_t len, RdcFormatted *out) {
    if (!out) return RDC_FMT_INVALID_AST;
    *out = (RdcFormatted){0};
    if (!source && len) return RDC_FMT_INVALID_SOURCE;
    RdcLexed lexed;
    RdcLexStatus ls = rdc_lex(source, len, &lexed);
    if (ls != RDC_LEX_OK)
        return ls == RDC_LEX_NO_MEMORY ? RDC_FMT_NO_MEMORY : RDC_FMT_INVALID_SOURCE;
    RdcFmtStatus status = RDC_FMT_INVALID_SOURCE;
    if (!lexed.error_count) {
        RdcParsedProgram program;
        RdcParseStatus ps = rdc_parse_program(&lexed, &program);
        if (ps == RDC_PARSE_OK) {
            status = rdc_format_program(&lexed, &program, out);
            rdc_program_free(&program);
        } else if (ps == RDC_PARSE_NO_MEMORY) {
            status = RDC_FMT_NO_MEMORY;
        }
    }
    rdc_lex_free(&lexed);
    return status;
}

void rdc_formatted_free(RdcFormatted *out) {
    free(out->data);
    *out = (RdcFormatted){0};
}
