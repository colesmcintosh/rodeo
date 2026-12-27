#include "block_internal.h"

#include <stdlib.h>

typedef struct RdcSyntaxPage {
    struct RdcSyntaxPage *prev;
    size_t used;
    RdcSyntaxCell cells[32];
} Page;

RdcSyntaxCell *rdc_syntax_alloc(Parser *p) {
    struct RdcBlockStorage *s = (struct RdcBlockStorage *)p;
    Page *b = s->pages;
    if (p->oom) return NULL;
    if (!b || b->used == sizeof b->cells / sizeof b->cells[0]) {
        Page *next = malloc(sizeof *next);
        if (!next) {
            p->oom = true;
            return NULL;
        }
        next->prev = b;
        next->used = 0;
        s->pages = b = next;
    }
    return &b->cells[b->used++];
}

static RdcBlockError *append_error(Parser *p, size_t extra) {
    struct RdcBlockStorage *s = (struct RdcBlockStorage *)p;
    if (p->oom) return NULL;
    RdcBlockError *e = extra > SIZE_MAX - sizeof *e ? NULL : malloc(sizeof *e + extra);
    if (!e) {
        p->oom = true;
        return NULL;
    }
    e->next = NULL;
    *s->tail = e;
    s->tail = &e->next;
    return e;
}

static void diagnostic(Parser *p, RdcExprError error) {
    RdcBlockError *e = append_error(p, 0);
    if (e) e->diagnostic = error;
}

static RdcText string(const char *s) {
    return (RdcText){s, strlen(s)};
}

/* Build the three name-dependent diagnostics without printf width limits.
 * The bytes following the diagnostic live until the block is freed. */
static void missing_type(Parser *p, const RdcToken *keyword, RdcText name) {
    bool payload = keyword->kind == RDC_IDENT;
    bool loop = keyword->kind == RDC_FOR;
    const char *prefix = payload ? "missing type on match payload `" :
                         loop ? "missing type on loop variable `" : "missing type on `";
    const char *suffix = payload ? ": Type)`" : loop ? ": Type in ...`" :
                         ": Type = ...` with an explicit type";
    RdcText who = payload ? keyword->as.text :
                  string(loop ? "for" : keyword->kind == RDC_VAR ? "var" : "let");
    RdcText parts[] = {string(prefix), name, string("`"), string("write `"), who,
                       string(payload ? "(" : " "), name, string(suffix)};
    size_t len = 0;
    for (size_t i = 0; i < sizeof parts / sizeof parts[0]; i++) {
        if (parts[i].len > SIZE_MAX - len) {
            p->oom = true;
            return;
        }
        len += parts[i].len;
    }
    RdcBlockError *e = append_error(p, len);
    if (!e) return;
    char *buf = (char *)(e + 1);
    size_t offset = 0;
    for (size_t i = 0; i < sizeof parts / sizeof parts[0]; i++) {
        memcpy(buf + offset, parts[i].data, parts[i].len);
        offset += parts[i].len;
    }
    size_t split = parts[0].len + name.len + 1;
    e->diagnostic = (RdcExprError){
        .span = p->at->span, .code = string(payload ? "E0147" : loop ? "E0140" : "E0134"),
        .message = {buf, split}, .fix = {buf + split, len - split}
    };
}

static RdcStmt *start_stmt(Parser *p, RdcStmtKind kind) {
    RdcSyntaxCell *cell = rdc_syntax_alloc(p);
    if (!cell) return NULL;
    cell->stmt = (RdcStmt){.kind = kind, .range.first = p->at};
    return &cell->stmt;
}

static bool stmt_end(const Parser *p) {
    return p->at->kind == RDC_NEWLINE || p->at->kind == RDC_RBRACE || p->at->kind == RDC_EOF;
}

static RdcStmt *assign_or_expr(Parser *p, unsigned depth) {
    RdcExpr *first = rdc_consume_expr(p, depth);
    if (!first) return NULL;
    RdcStmt *s = start_stmt(p, RDC_STMT_EXPR);
    if (!s) return NULL;
    s->range.first = first->range.first;
    if (take(p, RDC_EQ)) {
        s->kind = RDC_STMT_ASSIGN;
        s->as.assign.target = first;
        s->as.assign.value = rdc_consume_expr(p, depth);
        if (!s->as.assign.value) return NULL;
    } else {
        s->as.expr = first;
    }
    s->range.last = p->at - 1;
    return s;
}

static RdcType *annotation(Parser *p, unsigned depth, const RdcToken *keyword) {
    if (!take(p, RDC_COLON)) {
        missing_type(p, keyword, p->at[-1].as.text);
        return NULL;
    }
    return rdc_consume_type(p, depth);
}

static bool for_loop(Parser *p, RdcStmt *s, unsigned depth) {
    s->as.loop.name = p->at;
    if (!expect(p, RDC_IDENT, "E0139", "expected a loop variable")) return false;
    s->as.loop.type = annotation(p, depth, s->range.first);
    if (!s->as.loop.type || !expect(p, RDC_IN, "E0141", "expected `in` after loop variable type"))
        return false;
    s->as.loop.iter = rdc_condition(p, depth);
    if (!s->as.loop.iter) return false;
    s->as.loop.end = NULL;
    if (take(p, RDC_DOTDOT)) {
        s->as.loop.end = rdc_condition(p, depth);
        if (!s->as.loop.end) return false;
    }
    s->as.loop.filter = NULL;
    if (take(p, RDC_WHERE)) {
        s->as.loop.filter = rdc_condition(p, depth);
        if (!s->as.loop.filter) return false;
    }
    s->as.loop.body = rdc_consume_block(p, depth);
    return s->as.loop.body != NULL;
}

static bool control(Parser *p, RdcStmt *head, unsigned depth) {
    /* An else-if chain doesn't add block nesting. Parse and finish it iteratively. */
    RdcStmt *s = head;
    for (;;) {
        s->as.control.condition = rdc_condition(p, depth);
        if (!s->as.control.condition) return false;
        s->as.control.body = rdc_consume_block(p, depth);
        if (!s->as.control.body) return false;
        s->as.control.else_if = NULL;
        s->as.control.otherwise = NULL;
        if (s->kind == RDC_STMT_WHILE || !take(p, RDC_ELSE)) break;
        if (p->at->kind != RDC_IF) {
            s->as.control.otherwise = rdc_consume_block(p, depth);
            if (!s->as.control.otherwise) return false;
            break;
        }
        s->as.control.else_if = start_stmt(p, RDC_STMT_IF);
        s = s->as.control.else_if;
        if (!s) return false;
        p->at++;
    }
    for (s = head; s; s = s->as.control.else_if) s->range.last = p->at - 1;
    return true;
}

static bool pattern(Parser *p, RdcMatchArm *arm, unsigned depth) {
    const RdcToken *first = p->at;
    if (take(p, RDC_TRUE) || take(p, RDC_FALSE)) {
        arm->kind = RDC_PATTERN_BOOL;
    } else if (!take(p, RDC_IDENT)) {
        report(p, first->span, "E0149", "expected a match pattern",
               "use a variant name, `Ok(value: T)`, `Err(error: Error)`, `true`, `false`, or `_`");
        return false;
    } else if (first->as.text.len == 1 && first->as.text.data[0] == '_') {
        arm->kind = RDC_PATTERN_WILDCARD;
    } else {
        arm->kind = RDC_PATTERN_VARIANT;
        if (take(p, RDC_LPAREN)) {
            RdcPayload **tail = &arm->bindings;
            newlines(p);
            while (p->at->kind != RDC_RPAREN && p->at->kind != RDC_EOF) {
                const RdcToken *name = p->at;
                if (!expect(p, RDC_IDENT, "E0146", "expected a payload binding name")) return false;
                RdcType *type = annotation(p, depth, first);
                if (!type) return false;
                RdcSyntaxCell *cell = rdc_syntax_alloc(p);
                if (!cell) return false;
                cell->payload = (RdcPayload){.name = name, .type = type};
                *tail = &cell->payload;
                tail = &cell->payload.next;
                if (!comma(p)) break;
            }
            if (!expect(p, RDC_RPAREN, "E0148", "expected `)` after match payload")) return false;
        }
    }
    arm->pattern = (RdcRange){first, p->at - 1};
    return true;
}

static bool match_body(Parser *p, RdcStmt *s, unsigned depth) {
    s->as.match.value = rdc_condition(p, depth);
    if (!s->as.match.value || !expect(p, RDC_LBRACE, "E0143", "expected `{` after match value"))
        return false;
    s->as.match.arms = NULL;
    RdcMatchArm **tail = &s->as.match.arms;
    newlines(p);
    while (p->at->kind != RDC_RBRACE && p->at->kind != RDC_EOF) {
        RdcSyntaxCell *cell = rdc_syntax_alloc(p);
        if (!cell) return false;
        RdcMatchArm *arm = &cell->arm;
        *arm = (RdcMatchArm){.range.first = p->at};
        const char *msg = "expected `=>` after match pattern";
        if (!pattern(p, arm, depth) || !expect(p, RDC_EQ, "E0144", msg) ||
            !expect(p, RDC_GT, "E0144", msg)) return false;
        if (p->at->kind == RDC_LBRACE) {
            arm->block = rdc_consume_block(p, depth);
            if (!arm->block) return false;
        } else {
            RdcTokenKind k = p->at->kind;
            if (k == RDC_BREAK || k == RDC_CONTINUE) {
                report(p, p->at->span, "E0163", k == RDC_BREAK ?
                       "`break` needs a block in a match arm" : "`continue` needs a block in a match arm",
                       k == RDC_BREAK ? "write `=> { break }`" : "write `=> { continue }`");
            }
            arm->statement = (k == RDC_RETURN || k == RDC_BREAK || k == RDC_CONTINUE)
                ? rdc_consume_stmt(p, depth) : assign_or_expr(p, depth);
            if (!arm->statement) return false;
        }
        arm->range.last = p->at - 1;
        *tail = arm;
        tail = &arm->next;
        comma(p); /* optional between arms */
    }
    return expect(p, RDC_RBRACE, "E0145", "expected `}` to close match");
}

RdcStmt *rdc_consume_stmt(Parser *p, unsigned depth) {
    RdcStmtKind kind;
    switch (p->at->kind) {
        case RDC_LET: kind = RDC_STMT_LET; break;
        case RDC_VAR: kind = RDC_STMT_VAR; break;
        case RDC_IF: kind = RDC_STMT_IF; break;
        case RDC_WHILE: kind = RDC_STMT_WHILE; break;
        case RDC_FOR: kind = RDC_STMT_FOR; break;
        case RDC_MATCH: kind = RDC_STMT_MATCH; break;
        case RDC_RETURN: kind = RDC_STMT_RETURN; break;
        case RDC_CONTINUE: kind = RDC_STMT_CONTINUE; break;
        case RDC_BREAK: kind = RDC_STMT_BREAK; break;
        default: return assign_or_expr(p, depth);
    }
    RdcStmt *s = start_stmt(p, kind);
    if (!s) return NULL;
    p->at++;
    switch (kind) {
        case RDC_STMT_LET: case RDC_STMT_VAR:
            s->as.binding.name = p->at;
            if (!expect(p, RDC_IDENT, "E0133", "expected a binding name")) return NULL;
            s->as.binding.type = annotation(p, depth, s->range.first);
            if (!s->as.binding.type || !expect(p, RDC_EQ, "E0135", "expected `=` in binding"))
                return NULL;
            s->as.binding.value = rdc_consume_expr(p, depth);
            if (!s->as.binding.value) return NULL;
            break;
        case RDC_STMT_RETURN:
            s->as.expr = NULL;
            if (!stmt_end(p)) {
                s->as.expr = rdc_consume_expr(p, depth);
                if (!s->as.expr) return NULL;
            }
            break;
        case RDC_STMT_IF: case RDC_STMT_WHILE:
            if (!control(p, s, depth)) return NULL;
            break;
        case RDC_STMT_FOR:
            if (!for_loop(p, s, depth)) return NULL;
            break;
        case RDC_STMT_MATCH:
            if (!match_body(p, s, depth)) return NULL;
            break;
        default: break; /* break and continue */
    }
    s->range.last = p->at - 1;
    return s;
}

static bool recover_match(Parser *p, unsigned depth) {
    /* The expression parser already reported E0163. Consume a full match to
     * avoid treating its arms as statements after the rejected expression. */
    return rdc_consume_stmt(p, depth) != NULL;
}

RdcBlock *rdc_consume_block(Parser *p, unsigned depth) {
    const RdcToken *first = p->at;
    if (!enter(p, depth) || !expect(p, RDC_LBRACE, "E0130", "expected `{` to start a block"))
        return NULL;
    RdcStmt *head = NULL, **tail = &head;
    newlines(p);
    while (p->at->kind != RDC_RBRACE && p->at->kind != RDC_EOF) {
        RdcStmt *s = rdc_consume_stmt(p, depth + 1);
        if (p->oom) return NULL;
        if (s) {
            *tail = s;
            tail = &s->next;
            if (!stmt_end(p)) {
                report(p, p->at->span, "E0131", "expected a newline between statements",
                       "put each statement on its own line; Rodeo has no semicolons");
            }
        }
        while (!stmt_end(p)) p->at++;
        newlines(p);
    }
    if (!expect(p, RDC_RBRACE, "E0132", "expected `}` to close block")) return NULL;
    RdcSyntaxCell *cell = rdc_syntax_alloc(p);
    if (!cell) return NULL;
    cell->block = (RdcBlock){.range = {first, p->at - 1}, .statements = head};
    return &cell->block;
}

RdcParseStatus rdc_parser_start(const RdcLexed *lexed, struct RdcBlockStorage **storage) {
    if (!lexed->token_count || !lexed->tokens ||
        lexed->tokens[lexed->token_count - 1].kind != RDC_EOF) return RDC_PARSE_INVALID_TOKENS;
    struct RdcBlockStorage *s = malloc(sizeof *s);
    if (!s) return RDC_PARSE_NO_MEMORY;
    *s = (struct RdcBlockStorage){
        .parser = {.at = lexed->tokens, .out = &s->expressions,
                   .diagnostic = diagnostic, .recover_match = recover_match},
        .tail = &s->errors
    };
    *storage = s;
    return RDC_PARSE_OK;
}

void rdc_parser_free(struct RdcBlockStorage *s) {
    if (!s) return;
    while (s->errors) {
        RdcBlockError *next = s->errors->next;
        free(s->errors);
        s->errors = next;
    }
    while (s->pages) {
        Page *prev = s->pages->prev;
        free(s->pages);
        s->pages = prev;
    }
    rdc_expr_free(&s->expressions);
    free(s);
}

RdcParseStatus rdc_parse_block(const RdcLexed *lexed, RdcParsedBlock *out) {
    *out = (RdcParsedBlock){0};
    RdcParseStatus status = rdc_parser_start(lexed, &out->storage);
    if (status != RDC_PARSE_OK) return status;
    Parser *p = &out->storage->parser;
    out->root = rdc_consume_block(p, 0);
    if (p->oom) {
        rdc_block_free(out);
        return RDC_PARSE_NO_MEMORY;
    }
    out->next = p->at;
    out->errors = out->storage->errors;
    return RDC_PARSE_OK;
}

void rdc_block_free(RdcParsedBlock *out) {
    rdc_parser_free(out->storage);
    *out = (RdcParsedBlock){0};
}

RdcParseStatus rdc_parse_interpolation(const RdcLexed *lexed, RdcParsedInterpolation *out) {
    *out = (RdcParsedInterpolation){0};
    RdcParseStatus status = rdc_parser_start(lexed, &out->storage);
    if (status != RDC_PARSE_OK) return status;
    Parser *p = &out->storage->parser;
    out->root = rdc_consume_standalone(p);
    if (p->oom) {
        rdc_interpolation_free(out);
        return RDC_PARSE_NO_MEMORY;
    }
    out->errors = out->storage->errors;
    return RDC_PARSE_OK;
}

void rdc_interpolation_free(RdcParsedInterpolation *out) {
    rdc_parser_free(out->storage);
    *out = (RdcParsedInterpolation){0};
}
