#include "session.h"

#include <stdlib.h>
#include <string.h>

/* Each entry is on the destruction stack and one or two ordered lists.
 * Never splice together the input ASTs or change their token ranges. */
typedef struct RdcSessionNode {
    struct RdcSessionNode *previous;
    void *owner;
    void (*release)(void *);
    RdcSessionItem item;
    RdcSessionBody body;
    RdcSessionBinding binding;
    char source[];
} Node;

static bool equal(RdcText a, RdcText b) {
    return a.len == b.len && (!a.len || !memcmp(a.data, b.data, a.len));
}

/* Rust str::trim on valid UTF-8 from the lexer, independent of locale. */
static bool whitespace(const unsigned char *p, size_t len) {
    if (*p < 0x80) return (*p >= 9 && *p <= 13) || *p == 32;
    if (len < 2) return false;
    if (*p == 0xc2) return p[1] == 0x85 || p[1] == 0xa0;
    if (len < 3) return false;
    if (*p == 0xe1) return p[1] == 0x9a && p[2] == 0x80;
    if (*p == 0xe3) return p[1] == 0x80 && p[2] == 0x80;
    if (*p != 0xe2) return false;
    if (p[1] == 0x81) return p[2] == 0x9f;
    return p[1] == 0x80 && ((p[2] >= 0x80 && p[2] <= 0x8a) ||
                           p[2] == 0xa8 || p[2] == 0xa9 || p[2] == 0xaf);
}

static RdcText trim(RdcText src) {
    const unsigned char *p = (const unsigned char *)src.data;
    size_t first = 0, last = src.len;
    while (first < last && whitespace(p + first, last - first)) {
        do ++first; while (first < last && (p[first] & 0xc0) == 0x80);
    }
    while (first < last) {
        size_t i = last - 1;
        while (i > first && (p[i] & 0xc0) == 0x80) --i;
        if (!whitespace(p + i, last - i)) break;
        last = i;
    }
    return (RdcText){src.data + first, last - first};
}

void rdc_session_discard(RdcSessionInput *in) {
    RdcSessionInput old = *in;
    *in = (RdcSessionInput){0};
    if (old.release) old.release(old.owner);
}

void rdc_session_reset(RdcSession *s) {
    while (s->top) {
        Node *n = s->top;
        s->top = n->previous;
        free((void *)n->binding.literal.data);
        if (n->release) n->release(n->owner);
        free(n);
    }
    *s = (RdcSession){0};
}

static RdcSessionBinding *find(const RdcSession *s, RdcText name) {
    for (RdcSessionBinding *b = s->bindings; b; b = b->next)
        if (equal(b->name, name)) return b;
    return NULL;
}

static RdcSessionStatus copy_literal(RdcText literal, RdcText *out) {
    if (!literal.data || !literal.len) return RDC_SESSION_INVALID;
    if (literal.len > PTRDIFF_MAX) return RDC_SESSION_NO_MEMORY;
    char *copy = malloc(literal.len);
    if (!copy) return RDC_SESSION_NO_MEMORY;
    memcpy(copy, literal.data, literal.len);
    *out = (RdcText){copy, literal.len};
    return RDC_SESSION_OK;
}

RdcSessionStatus rdc_session_commit(RdcSession *s, RdcSessionInput *in) {
    const RdcItem *item = in->item;
    const RdcStmt *stmt = in->stmt;
    if (!item && !stmt) {
        rdc_session_discard(in);
        return RDC_SESSION_OK;
    }
    if ((item && stmt) || !in->source.data || (stmt && stmt->next))
        return RDC_SESSION_INVALID;
    bool bind = stmt && (stmt->kind == RDC_STMT_LET || stmt->kind == RDC_STMT_VAR);
    if ((item || bind) && !in->release) return RDC_SESSION_INVALID;
    if (item) {
        if (item->next || !item->name) return RDC_SESSION_INVALID;
        for (const RdcSessionItem *i = s->items; i; i = i->next)
            if (i->ast->kind == item->kind && equal(i->ast->name->as.text, item->name->as.text))
                return RDC_SESSION_DUPLICATE;
    }
    if (bind) {
        if (!stmt->as.binding.name || !stmt->as.binding.type || !in->ty)
            return RDC_SESSION_INVALID;
        if (find(s, stmt->as.binding.name->as.text)) return RDC_SESSION_DUPLICATE;
    }

    if (in->source.len > PTRDIFF_MAX - sizeof(Node)) return RDC_SESSION_NO_MEMORY;
    RdcText src = trim(in->source);
    if (!src.len) return RDC_SESSION_INVALID;
    Node *n = malloc(sizeof *n + src.len);
    if (!n) return RDC_SESSION_NO_MEMORY;
    *n = (Node){.previous = s->top};
    memcpy(n->source, src.data, src.len);
    src.data = n->source;
    if (bind) {
        RdcSessionStatus status = copy_literal(in->placeholder, &n->binding.literal);
        if (status != RDC_SESSION_OK) {
            free(n);
            return status;
        }
        n->binding.name = stmt->as.binding.name->as.text;
        n->binding.type_ast = stmt->as.binding.type;
        n->binding.ty = in->ty;
        n->binding.mutable = stmt->kind == RDC_STMT_VAR;
    }

    /* All fallible work precedes publication. */
    if (item) {
        n->item.ast = item;
        n->item.source = src;
        if (s->last_item) s->last_item->next = &n->item;
        else s->items = &n->item;
        s->last_item = &n->item;
    } else {
        n->body.source = src;
        if (s->last_body) s->last_body->next = &n->body;
        else s->body = &n->body;
        s->last_body = &n->body;
        if (bind) {
            if (s->last_binding) s->last_binding->next = &n->binding;
            else s->bindings = &n->binding;
            s->last_binding = &n->binding;
            ++s->binding_count;
        }
    }
    s->top = n;
    if (item || bind) {
        n->owner = in->owner;
        n->release = in->release;
        *in = (RdcSessionInput){0};
    } else rdc_session_discard(in);
    return RDC_SESSION_OK;
}

RdcSessionStatus rdc_session_snapshot_names(const RdcSession *s, RdcText extra,
                                            RdcText **names, size_t *count) {
    *names = NULL;
    *count = 0;
    if (extra.len && !extra.data) return RDC_SESSION_INVALID;
    bool add = extra.len && !find(s, extra);
    if (s->binding_count > PTRDIFF_MAX / sizeof(RdcText) - add) return RDC_SESSION_NO_MEMORY;
    size_t n = s->binding_count + add;
    if (!n) return RDC_SESSION_OK;
    RdcText *list = malloc(n * sizeof *list);
    if (!list) return RDC_SESSION_NO_MEMORY;
    size_t i = 0;
    for (const RdcSessionBinding *b = s->bindings; b; b = b->next) list[i++] = b->name;
    if (add) list[i] = extra;
    *names = list;
    *count = n;
    return RDC_SESSION_OK;
}

RdcSessionStatus rdc_session_update(RdcSession *s, const RdcLiteralUpdate *updates,
                                    size_t count) {
    static const char result[] = "__repl_value";
    typedef struct { RdcSessionBinding *target; RdcText copy; } Change;
    if (!count) return RDC_SESSION_OK;
    if (!updates) return RDC_SESSION_INVALID;
    if (count > PTRDIFF_MAX / sizeof(Change)) return RDC_SESSION_NO_MEMORY;
    Change *changes = malloc(count * sizeof *changes);
    if (!changes) return RDC_SESSION_NO_MEMORY;
    RdcSessionStatus status = RDC_SESSION_OK;
    size_t used = 0;
    for (size_t i = 0; i < count; ++i) {
        RdcText name = updates[i].name;
        if (name.len && !name.data) {
            status = RDC_SESSION_INVALID;
            break;
        }
        if (equal(name, (RdcText){result, sizeof result - 1})) continue;
        RdcSessionBinding *b = find(s, name);
        if (!b) continue;
        status = copy_literal(updates[i].literal, &changes[used].copy);
        if (status != RDC_SESSION_OK) break;
        changes[used++].target = b;
    }
    /* Copy first, even when a literal aliases another binding. Applying
     * changes in input order makes the last update to a name win. */
    for (size_t i = 0; i < used; ++i) {
        RdcSessionBinding *b = changes[i].target;
        if (status == RDC_SESSION_OK) {
            free((void *)b->literal.data);
            b->literal = changes[i].copy;
        } else free((void *)changes[i].copy.data);
    }
    free(changes);
    return status;
}

typedef struct {
    char *data;
    size_t len, cap;
} Buffer;

static bool reserve(Buffer *b, size_t len) {
    if (len >= SIZE_MAX - b->len) return false;
    size_t need = b->len + len + 1;
    if (b->data && need <= b->cap) return true;
    size_t cap = b->cap ? b->cap : 128;
    while (cap < need) {
        if (cap > PTRDIFF_MAX / 2) return false;
        cap *= 2;
    }
    char *p = realloc(b->data, cap);
    if (!p) return false;
    b->data = p;
    b->cap = cap;
    return true;
}

static bool append(Buffer *b, const char *text, size_t len) {
    if (!reserve(b, len)) return false;
    if (len) memcpy(b->data + b->len, text, len);
    b->len += len;
    return true;
}

#define PUT(b, str) append(b, str, sizeof(str) - 1)

/* str::lines strips a CR only when immediately followed by LF. */
static RdcText next_line(RdcText *text) {
    const char *lf = memchr(text->data, '\n', text->len);
    RdcText line = *text;
    if (lf) {
        size_t n = (size_t)(lf - text->data);
        line.len = n - (n && text->data[n - 1] == '\r');
        text->data += n + 1;
        text->len -= n + 1;
    } else text->len = 0;
    return line;
}

static bool definitions(const RdcSession *s, Buffer *out) {
    for (const RdcSessionItem *i = s->items; i; i = i->next) {
        RdcText src = i->source, first = next_line(&src);
        if ((out->len && !PUT(out, "\n")) || !append(out, first.data, first.len)) return false;
    }
    for (const RdcSessionBinding *b = s->bindings; b; b = b->next) {
        if ((out->len && !PUT(out, "\n")) || !append(out, b->mutable ? "var " : "let ", 4) ||
            !append(out, b->name.data, b->name.len) || !PUT(out, ": ")) return false;
        size_t n = rdc_ty_display(b->ty, NULL, 0);
        if (!reserve(out, n) || rdc_ty_display(b->ty, out->data + out->len, n + 1) != n)
            return false;
        out->len += n;
    }
    return true;
}

static bool saved_source(const RdcSession *s, Buffer *out) {
    for (const RdcSessionItem *i = s->items; i; i = i->next)
        if (!append(out, i->source.data, i->source.len) || !PUT(out, "\n\n")) return false;
    if (!PUT(out, "fn main() -> !void {\n")) return false;
    for (const RdcSessionBody *b = s->body; b; b = b->next) {
        RdcText src = b->source;
        while (src.len) {
            RdcText line = next_line(&src);
            if (!PUT(out, "    ") || !append(out, line.data, line.len) || !PUT(out, "\n"))
                return false;
        }
    }
    return PUT(out, "}\n");
}

static char *finish(Buffer *b, size_t *len, bool ok) {
    if (!ok || !reserve(b, 0)) {
        free(b->data);
        *len = 0;
        return NULL;
    }
    b->data[b->len] = 0;
    *len = b->len;
    return b->data;
}

char *rdc_session_defs(const RdcSession *s, size_t *len) {
    Buffer b = {0};
    return finish(&b, len, definitions(s, &b));
}

char *rdc_session_save(const RdcSession *s, size_t *len) {
    Buffer b = {0};
    return finish(&b, len, saved_source(s, &b));
}
