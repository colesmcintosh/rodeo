#include "synthesis.h"
#include "buffer.h"
#include <limits.h>
#include <stdio.h>
#include "../parser_internal.h"

#include <stdlib.h>

/* Span::dummy(). Only the synthetic nodes receive these positions. */
#define DUMMY {{0, 1, 1}, {0, 1, 1}}
#define TOKEN(k) {.kind = k, .span = DUMMY}
#define IDENT(s) {.kind = RDC_IDENT, .span = DUMMY, .as.text = {s, sizeof(s) - 1}}

static const RdcToken main_tokens[] = {
    TOKEN(RDC_FN), IDENT("main"), TOKEN(RDC_LPAREN), TOKEN(RDC_RPAREN),
    TOKEN(RDC_ARROW), TOKEN(RDC_BANG), IDENT("void"), TOKEN(RDC_LBRACE), TOKEN(RDC_RBRACE)
};
static const RdcToken result = IDENT("__repl_value");

typedef struct {
    RdcStmt stmt;
    RdcToken tokens[2];
    RdcType type;
    char *source;
    RdcLexed lexed;
    RdcParsedExpr parsed;
} Restore;

typedef struct RdcProgramStorage {
    RdcType ret, inner;
    RdcBlock body;
    Restore *bindings;
    size_t count;
    RdcStmt *extra;
    RdcToken *tokens;
    size_t used, capacity;
    RdcParsedExpr types;
    bool eval;
} Storage;

void rdc_session_program_free(RdcSessionProgram *p) {
    Storage *a = p->storage;
    if (a) {
        for (size_t i = 0; i < a->count; ++i) {
            Restore *b = &a->bindings[i];
            rdc_expr_free(&b->parsed);
            rdc_lex_free(&b->lexed);
            free(b->source);
        }
        free(a->bindings);
        free(a->extra);
        rdc_expr_free(&a->types);
        free(a->tokens);
        free(a);
    }
    free(p->items);
    free(p->snapshot_names);
    *p = (RdcSessionProgram){0};
}

static bool identifier(RdcText s) {
    if (!s.data || !s.len) return false;
    for (size_t i = 0; i < s.len; ++i) {
        char c = s.data[i];
        if (c != '_' && !(c >= 'A' && c <= 'Z') && !(c >= 'a' && c <= 'z') &&
            !(i && c >= '0' && c <= '9')) return false;
    }
    return true;
}

static bool same(RdcText a, RdcText b) {
    return a.len == b.len && !memcmp(a.data, b.data, a.len);
}

static RdcSessionStatus restore(Restore *r, const RdcSessionBinding *b) {
    /* Identifiers can borrow the literal. Give the lexer a stable copy
     * independent of subsequent snapshot updates. */
    r->source = malloc(b->literal.len);
    if (!r->source) return RDC_SESSION_NO_MEMORY;
    memcpy(r->source, b->literal.data, b->literal.len);
    RdcLexStatus status = rdc_lex(r->source, b->literal.len, &r->lexed);
    if (status == RDC_LEX_NO_MEMORY) return RDC_SESSION_NO_MEMORY;
    if (status != RDC_LEX_OK || r->lexed.error_count) return RDC_SESSION_INVALID;
    Parser p = {.at = r->lexed.tokens, .out = &r->parsed};
    newlines(&p);
    RdcExpr *expr = rdc_consume_expr(&p, 0);
    if (p.oom) return RDC_SESSION_NO_MEMORY;
    if (!expr || r->parsed.error.code.data) return RDC_SESSION_INVALID;
    newlines(&p);
    if (p.at->kind != RDC_EOF) return RDC_SESSION_INVALID;

    r->tokens[0] = (RdcToken)TOKEN(b->mutable ? RDC_VAR : RDC_LET);
    r->tokens[1] = (RdcToken){.kind = RDC_IDENT, .span = DUMMY, .as.text = b->name};
    r->type = *b->type_ast;
    r->stmt = (RdcStmt){
        .kind = b->mutable ? RDC_STMT_VAR : RDC_STMT_LET,
        .range = {r->tokens, r->tokens + 1},
        .as.binding = {r->tokens + 1, &r->type, expr}
    };
    return RDC_SESSION_OK;
}

/* Convert a semantic result type using the parser's type grammar. Supplying
 * tokens directly keeps synthetic spans and avoids interpreting name bytes
 * as source syntax. */
static bool push(Storage *a, RdcToken token) {
    if (a->used == a->capacity) {
        if (a->capacity > PTRDIFF_MAX / sizeof token / 2) return false;
        size_t cap = a->capacity ? a->capacity * 2 : 16;
        RdcToken *v = realloc(a->tokens, cap * sizeof *v);
        if (!v) return false;
        a->tokens = v;
        a->capacity = cap;
    }
    a->tokens[a->used++] = token;
    return true;
}

static RdcSessionStatus type_tokens(Storage *a, const RdcTy *ty, unsigned depth) {
    if (!ty || depth >= 256) return RDC_SESSION_INVALID;
    static const char *const simple[] = {
        [RDC_TY_I64] = "i64", [RDC_TY_F64] = "f64", [RDC_TY_BOOL] = "bool",
        [RDC_TY_STR] = "str", [RDC_TY_VOID] = "void", [RDC_TY_DURATION] = "Duration",
        [RDC_TY_ERROR] = "Error"
    };
    RdcSessionStatus status;
    RdcText name;
#define ADD(t) do { if (!push(a, (RdcToken)t)) return RDC_SESSION_NO_MEMORY; } while (0)
    switch (ty->kind) {
    case RDC_TY_I64: case RDC_TY_F64: case RDC_TY_BOOL: case RDC_TY_STR:
    case RDC_TY_VOID: case RDC_TY_DURATION: case RDC_TY_ERROR:
        name = (RdcText){simple[ty->kind], strlen(simple[ty->kind])};
        break;
    case RDC_TY_UNKNOWN: case RDC_TY_FN:
        name = (RdcText){"i64", 3};
        break;
    case RDC_TY_STRUCT: case RDC_TY_ENUM:
        name = ty->as.name;
        break;
    case RDC_TY_RESULT:
        ADD(TOKEN(RDC_BANG));
        return type_tokens(a, ty->as.inner, depth + 1);
    case RDC_TY_MAP:
        ADD(TOKEN(RDC_LBRACE));
        status = type_tokens(a, ty->as.map.key, depth + 1);
        if (status != RDC_SESSION_OK) return status;
        ADD(TOKEN(RDC_COLON));
        status = type_tokens(a, ty->as.map.value, depth + 1);
        if (status != RDC_SESSION_OK) return status;
        ADD(TOKEN(RDC_RBRACE));
        return RDC_SESSION_OK;
    case RDC_TY_LIST: case RDC_TY_HANDLE:
        if (ty->kind == RDC_TY_LIST) {
            ADD(TOKEN(RDC_LBRACKET));
        } else {
            ADD(IDENT("task"));
            ADD(TOKEN(RDC_DOT));
            ADD(IDENT("Handle"));
            ADD(TOKEN(RDC_LT));
        }
        status = type_tokens(a, ty->as.inner, depth + 1);
        if (status != RDC_SESSION_OK) return status;
        ADD(TOKEN(ty->kind == RDC_TY_LIST ? RDC_RBRACKET : RDC_GT));
        return RDC_SESSION_OK;
    default:
        return RDC_SESSION_INVALID;
    }
    if (!name.data || !name.len) return RDC_SESSION_INVALID;
    const char *dot = memchr(name.data, '.', name.len);
    if (dot) {
        size_t n = (size_t)(dot - name.data);
        if (!n || n + 1 == name.len) return RDC_SESSION_INVALID;
        RdcToken prefix = TOKEN(RDC_IDENT);
        prefix.as.text = (RdcText){name.data, n};
        if (!identifier(prefix.as.text)) return RDC_SESSION_INVALID;
        if (!push(a, prefix)) return RDC_SESSION_NO_MEMORY;
        ADD(TOKEN(RDC_DOT));
        name = (RdcText){dot + 1, name.len - n - 1};
    }
    if (!identifier(name)) return RDC_SESSION_INVALID;
    RdcToken id = TOKEN(RDC_IDENT);
    id.as.text = name;
    if (!push(a, id)) return RDC_SESSION_NO_MEMORY;
#undef ADD
    return RDC_SESSION_OK;
}

static RdcSessionStatus capture(Storage *a, const RdcTy *ty) {
    RdcSessionStatus status = type_tokens(a, ty, 0);
    if (status != RDC_SESSION_OK) return status;
    if (!push(a, (RdcToken)TOKEN(RDC_EOF))) return RDC_SESSION_NO_MEMORY;
    Parser p = {.at = a->tokens, .out = &a->types};
    RdcType *type = rdc_consume_type(&p, 0);
    if (p.oom) return RDC_SESSION_NO_MEMORY;
    if (!type || a->types.error.code.data || p.at->kind != RDC_EOF) return RDC_SESSION_INVALID;
    RdcStmt *stmt = a->extra;
    RdcExpr *value = stmt->as.expr;
    stmt->kind = RDC_STMT_LET;
    stmt->as.binding.name = &result;
    stmt->as.binding.type = type;
    stmt->as.binding.value = value;
    return RDC_SESSION_OK;
}

static RdcSessionStatus assemble(const RdcSession *s, const RdcItem *candidate,
                                  const RdcStmt *extra, RdcSessionProgram *out) {
    Storage *a = calloc(1, sizeof *a);
    if (!a) return RDC_SESSION_NO_MEMORY;
    out->storage = a;
    size_t count = candidate ? 2 : 1;
    for (const RdcSessionItem *i = s->items; i; i = i->next) ++count;
    out->items = calloc(count, sizeof *out->items);
    if (!out->items) return RDC_SESSION_NO_MEMORY;
    RdcItem *item = out->items;
    for (const RdcSessionItem *i = s->items; i; i = i->next) {
        *item = *i->ast;
        item->next = item + 1;
        ++item;
    }
    if (candidate) {
        if (!candidate->name || candidate->next) return RDC_SESSION_INVALID;
        if (candidate->kind == RDC_ITEM_FN && same(candidate->name->as.text, main_tokens[1].as.text))
            return RDC_SESSION_DUPLICATE;
        *item = *candidate;
        item->next = item + 1;
        ++item;
    }

    const RdcToken *t = main_tokens;
    a->inner = (RdcType){.kind = RDC_TYPE_NAMED, .range = {t + 6, t + 6}};
    a->ret = (RdcType){.kind = RDC_TYPE_RESULT, .range = {t + 5, t + 6}, .children = &a->inner};
    a->body.range = (RdcRange){t + 7, t + 8};
    *item = (RdcItem){.kind = RDC_ITEM_FN, .name = t + 1, .range = {t, t + 8},
                      .as.function = {.ret = &a->ret, .body = &a->body}};

    RdcStmt **tail = &a->body.statements;
    if (s->binding_count) {
        if (s->binding_count > PTRDIFF_MAX / sizeof *a->bindings) return RDC_SESSION_NO_MEMORY;
        a->bindings = calloc(s->binding_count, sizeof *a->bindings);
        if (!a->bindings) return RDC_SESSION_NO_MEMORY;
    }
    for (const RdcSessionBinding *b = s->bindings; b; b = b->next) {
        if (a->count == s->binding_count) return RDC_SESSION_INVALID;
        Restore *r = &a->bindings[a->count++];
        RdcSessionStatus status = restore(r, b);
        if (status != RDC_SESSION_OK) return status;
        *tail = &r->stmt;
        tail = &r->stmt.next;
    }
    if (a->count != s->binding_count) return RDC_SESSION_INVALID;
    if (extra) {
        size_t n = 0;
        for (const RdcStmt *p = extra; p; p = p->next) ++n;
        a->extra = calloc(n, sizeof *a->extra);
        if (!a->extra) return RDC_SESSION_NO_MEMORY;
        for (size_t i = 0; i < n; ++i, extra = extra->next) {
            a->extra[i] = *extra;
            *tail = &a->extra[i];
            tail = &a->extra[i].next;
        }
    }
    return RDC_SESSION_OK;
}

RdcSessionStatus rdc_session_program(const RdcSession *s, const RdcItem *candidate,
                                     const RdcStmt *extra, RdcSessionProgram *out) {
    *out = (RdcSessionProgram){0};
    RdcSessionStatus status = assemble(s, candidate, extra, out);
    if (status != RDC_SESSION_OK) rdc_session_program_free(out);
    return status;
}

RdcSessionStatus rdc_session_eval_program(const RdcSession *s, const RdcStmt *stmt,
                                          const RdcTy *expr_ty, RdcSessionProgram *out) {
    *out = (RdcSessionProgram){0};
    if (!stmt || stmt->next || (expr_ty && stmt->kind != RDC_STMT_EXPR)) return RDC_SESSION_INVALID;
    if (stmt->kind == RDC_STMT_EXPR && !stmt->as.expr) return RDC_SESSION_INVALID;
    if ((stmt->kind == RDC_STMT_LET || stmt->kind == RDC_STMT_VAR) && !stmt->as.binding.name)
        return RDC_SESSION_INVALID;
    RdcSessionStatus status = rdc_session_program(s, NULL, stmt, out);
    if (status != RDC_SESSION_OK) return status;
    out->storage->eval = true;
    RdcText extra = {0};
    if (stmt->kind == RDC_STMT_LET || stmt->kind == RDC_STMT_VAR)
        extra = stmt->as.binding.name->as.text;
    status = rdc_session_snapshot_names(s, extra, &out->snapshot_names, &out->snapshot_count);
    if (status == RDC_SESSION_OK && extra.len && out->snapshot_count == s->binding_count)
        status = RDC_SESSION_DUPLICATE;
    if (status == RDC_SESSION_OK && expr_ty && expr_ty->kind != RDC_TY_VOID) {
        for (size_t i = 0; i < out->snapshot_count; ++i)
            if (same(out->snapshot_names[i], result.as.text)) status = RDC_SESSION_DUPLICATE;
        if (status == RDC_SESSION_OK) status = capture(out->storage, expr_ty);
        if (status == RDC_SESSION_OK) out->result_name = result.as.text;
    }
    if (status != RDC_SESSION_OK) rdc_session_program_free(out);
    return status;
}

/* Names are both C string contents and unquoted local references. Do not
 * guess a C spelling different from the emitter's, or shadow the helpers. */
static bool reserved(RdcText name) {
    static const char *const words[] = {
        "__repl_names", "__repl_vals", "rd_repl_write_snapshot", "rd_repl_write_display",
        "RdVal", "NULL", "auto", "break", "case", "char", "const", "continue", "default",
        "do", "double", "else", "enum", "extern", "float", "for", "goto", "if", "inline",
        "int", "long", "register", "restrict", "return", "short", "signed", "sizeof",
        "static", "struct", "switch", "typedef", "union", "unsigned", "void", "volatile",
        "while", "_Alignas", "_Alignof", "_Atomic", "_Bool", "_Complex", "_Generic",
        "_Imaginary", "_Noreturn", "_Static_assert", "_Thread_local"
    };
    for (size_t i = 0; i < sizeof words / sizeof *words; ++i)
        if (same(name, (RdcText){words[i], strlen(words[i])})) return true;
    return false;
}

static bool path_ok(RdcText path) {
    return path.data && path.len && path.len <= PTRDIFF_MAX && !memchr(path.data, 0, path.len);
}

/* Also escape physical control bytes and adjacent '?' characters to prevent
 * C11 trigraph translation. Fixed-width octal cannot absorb a following digit. */
static bool path_literal(Buffer *b, RdcText path) {
    if (!PUT(b, "\"")) return false;
    for (size_t i = 0; i < path.len; ++i) {
        unsigned c = (unsigned char)path.data[i];
        if (c < 32 || c == 127 || (c == '?' && i + 1 < path.len && path.data[i + 1] == '?')) {
            char octal[5];
            snprintf(octal, sizeof octal, "\\%03o", c);
            if (!append(b, octal, 4)) return false;
        } else {
            if ((c == '"' || c == '\\') && !PUT(b, "\\")) return false;
            if (!append(b, path.data + i, 1)) return false;
        }
    }
    return PUT(b, "\"");
}

static bool names(Buffer *b, const RdcSessionProgram *p, bool quoted) {
    for (size_t i = 0; i < p->snapshot_count; ++i) {
        RdcText name = p->snapshot_names[i];
        if ((i && !PUT(b, ", ")) || (quoted && !PUT(b, "\"")) ||
            !append(b, name.data, name.len) || (quoted && !PUT(b, "\""))) return false;
    }
    return true;
}

static bool epilogue(Buffer *b, const RdcSessionProgram *p, RdcText snap, RdcText display) {
    if (!p->snapshot_count) {
        if (!PUT(b, "    rd_repl_write_snapshot(") || !path_literal(b, snap) ||
            !PUT(b, ", 0, NULL, NULL);\n")) return false;
    } else {
        char count[3 * sizeof(int) + 1];
        int n = snprintf(count, sizeof count, "%d", (int)p->snapshot_count);
        if (n < 0 || (size_t)n >= sizeof count) return false;
        if (!PUT(b, "    {\n        const char *__repl_names[] = {") || !names(b, p, true) ||
            !PUT(b, "};\n        RdVal __repl_vals[] = {") || !names(b, p, false) ||
            !PUT(b, "};\n        rd_repl_write_snapshot(") || !path_literal(b, snap) ||
            !PUT(b, ", ") || !append(b, count, (size_t)n) ||
            !PUT(b, ", __repl_names, __repl_vals);\n    }\n")) return false;
    }
    return !p->result_name.len ||
           (PUT(b, "    rd_repl_write_display(") && path_literal(b, display) &&
            PUT(b, ", __repl_value);\n"));
}

RdcSessionStatus rdc_session_epilogue(const RdcSessionProgram *p,
                                     RdcText snap, RdcText display, char **out) {
    *out = NULL;
    if (!p->storage || !p->storage->eval || p->snapshot_count > INT_MAX || !path_ok(snap) ||
        (p->result_name.len && (!path_ok(display) || same(snap, display)))) return RDC_SESSION_INVALID;
    for (size_t i = 0; i < p->snapshot_count; ++i) {
        RdcText name = p->snapshot_names[i];
        if (!identifier(name) || reserved(name)) return RDC_SESSION_INVALID;
        if (p->result_name.len && same(name, result.as.text)) return RDC_SESSION_DUPLICATE;
        for (size_t j = 0; j < i; ++j)
            if (same(name, p->snapshot_names[j])) return RDC_SESSION_DUPLICATE;
    }
    Buffer b = {0};
    size_t len;
    *out = finish(&b, &len, epilogue(&b, p, snap, display));
    return *out ? RDC_SESSION_OK : RDC_SESSION_NO_MEMORY;
}
