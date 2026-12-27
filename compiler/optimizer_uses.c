#include "optimizer_uses.h"

#include <stdlib.h>
#include <string.h>

typedef RdcValueName Name;

static bool ident(const RdcExpr *e) {
    return e->kind == RDC_EXPR_ATOM && e->range.first->kind == RDC_IDENT;
}

static int compare_name(const void *left, const void *right) {
    RdcText a = ((const Name *)left)->name;
    RdcText b = ((const Name *)right)->name;
    if (a.len != b.len) return a.len < b.len ? -1 : 1;
    return memcmp(a.data, b.data, a.len);
}

static Name *lookup(const RdcValueUses *uses, RdcText name) {
    if (!uses->count) return NULL;
    Name key = {.name = name};
    return bsearch(&key, uses->names, uses->count, sizeof key, compare_name);
}

const RdcValueName *rdc_value_use(const RdcValueUses *uses, RdcText name) {
    return lookup(uses, name);
}

static bool word(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

/* The reference splits at each '}', then takes everything following the first
 * '{' of each part. Escaped braces already have distinct lexer markers. */
static void count_interpolated(RdcValueUses *uses, RdcText text) {
    size_t i = 0;
    while (i < text.len) {
        if (text.data[i++] != '{') continue;
        while (i < text.len && text.data[i] != '}') {
            if (!word(text.data[i])) {
                i++;
                continue;
            }
            size_t start = i++;
            while (i < text.len && word(text.data[i])) i++;
            Name *n = lookup(uses, (RdcText){text.data + start, i - start});
            if (n) n->interpolated = true;
        }
    }
}

/* Follow the left spine and postfix chains iteratively. Only subexpressions
 * bounded by the parser's nesting and precedence limits need recursion. */
void rdc_count_value_uses(RdcValueUses *uses, const RdcExpr *e) {
    while (e) {
        switch (e->kind) {
            case RDC_EXPR_ATOM:
                if (ident(e)) {
                    Name *n = lookup(uses, e->range.first->as.text);
                    if (n) n->other = true;
                } else if (e->range.first->kind == RDC_STR) {
                    count_interpolated(uses, e->range.first->as.text);
                }
                return;
            case RDC_EXPR_GROUP: case RDC_EXPR_UNARY: case RDC_EXPR_TRY: case RDC_EXPR_FIELD:
                e = e->as.inner;
                break;
            case RDC_EXPR_BINARY: case RDC_EXPR_INDEX:
                rdc_count_value_uses(uses, e->as.pair.right);
                if (e->kind == RDC_EXPR_INDEX && ident(e->as.pair.left)) {
                    Name *n = lookup(uses, e->as.pair.left->range.first->as.text);
                    if (n) n->indexed = true;
                    return;
                }
                e = e->as.pair.left;
                break;
            case RDC_EXPR_CALL: case RDC_EXPR_LIST: case RDC_EXPR_MAP: case RDC_EXPR_STRUCT:
                for (const RdcArg *a = e->as.sequence.args; a; a = a->next) {
                    rdc_count_value_uses(uses, a->key);
                    rdc_count_value_uses(uses, a->value);
                }
                /* A struct name is a type, not a value. */
                e = e->kind == RDC_EXPR_CALL ? e->as.sequence.base : NULL;
                break;
            case RDC_EXPR_RECOVERED:
                return;
        }
    }
}

typedef struct {
    RdcValueUses *uses;
    const RdcUseRules *rules;
    size_t capacity;
    bool collecting;
} Walk;

static bool add_name(Walk *w, RdcText name) {
    RdcValueUses *u = w->uses;
    if (u->count == w->capacity) {
        if (w->capacity > SIZE_MAX / sizeof(Name) / 2) return false;
        size_t cap = w->capacity ? 2 * w->capacity : 8;
        Name *names = realloc(u->names, cap * sizeof *names);
        if (!names) return false;
        u->names = names;
        w->capacity = cap;
    }
    u->names[u->count++] = (Name){.name = name};
    return true;
}

/* Use the same statement walk twice so even uses before a shadowing
 * declaration count, without storing every identifier in the function. */
static bool statements(Walk *w, const RdcStmt *s) {
    RdcValueUses *uses = w->uses;
    for (; s; s = s->next) {
        switch (s->kind) {
            case RDC_STMT_LET: case RDC_STMT_VAR:
                if (w->collecting) {
                    if (w->rules->candidate(s->as.binding.value) &&
                        !add_name(w, s->as.binding.name->as.text)) return false;
                } else {
                    rdc_count_value_uses(uses, s->as.binding.value);
                }
                break;
            case RDC_STMT_ASSIGN:
                if (!w->collecting && !w->rules->assignment(uses, s)) return false;
                break;
            case RDC_STMT_RETURN: case RDC_STMT_EXPR:
                if (!w->collecting) rdc_count_value_uses(uses, s->as.expr);
                break;
            case RDC_STMT_IF: case RDC_STMT_WHILE:
                for (const RdcStmt *c = s; c; c = c->as.control.else_if) {
                    if (!w->collecting) rdc_count_value_uses(uses, c->as.control.condition);
                    if (!statements(w, c->as.control.body->statements)) return false;
                    const RdcBlock *other = c->as.control.otherwise;
                    if (other && !statements(w, other->statements)) return false;
                }
                break;
            case RDC_STMT_FOR:
                if (!w->collecting) {
                    if (!w->rules->skip_bare_iteration || s->as.loop.end ||
                        !ident(s->as.loop.iter))
                        rdc_count_value_uses(uses, s->as.loop.iter);
                    rdc_count_value_uses(uses, s->as.loop.end);
                    rdc_count_value_uses(uses, s->as.loop.filter);
                }
                if (!statements(w, s->as.loop.body->statements)) return false;
                break;
            case RDC_STMT_MATCH:
                if (!w->collecting) rdc_count_value_uses(uses, s->as.match.value);
                for (const RdcMatchArm *a = s->as.match.arms; a; a = a->next)
                    if (!statements(w, a->block ? a->block->statements : a->statement))
                        return false;
                break;
            case RDC_STMT_BREAK: case RDC_STMT_CONTINUE:
                break;
        }
    }
    return true;
}

bool rdc_collect_uses(const RdcBlock *body, const RdcUseRules *rules, RdcValueUses *out) {
    *out = (RdcValueUses){0};
    Walk w = {.uses = out, .rules = rules, .collecting = true};
    if (!statements(&w, body->statements)) {
        rdc_value_uses_free(out);
        return false;
    }
    if (!out->count) return true;
    Name *names = out->names;
    qsort(names, out->count, sizeof *names, compare_name);
    size_t n = 1;
    for (size_t i = 1; i < out->count; i++)
        if (compare_name(&names[i], &names[n - 1])) names[n++] = names[i];
    out->count = n;
    w.collecting = false;
    if (statements(&w, body->statements)) return true;
    rdc_value_uses_free(out);
    return false;
}

void rdc_value_uses_free(RdcValueUses *uses) {
    free(uses->names);
    *uses = (RdcValueUses){0};
}
