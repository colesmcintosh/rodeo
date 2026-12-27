#include "literal.h"
#include "internal/fmt.h"

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(sizeof(double) == sizeof(uint64_t), "snapshot f64 requires binary64");

typedef struct Temp {
    struct Temp *next;
    RdcTy ty;
    char name[];
} Temp;

typedef struct {
    Fmt fmt;
    const RdcItem *items;
    RdcLiteralStatus status;
} Literal;

#define TEXT(s) ((RdcText){s, sizeof(s) - 1})
#define IS(t, s) equal(t, TEXT(s))

static bool equal(RdcText a, RdcText b) {
    return a.len == b.len && (!a.len || (a.data && b.data && !memcmp(a.data, b.data, a.len)));
}

static bool append(Literal *l, RdcText s) {
    return rdc_fmt_bytes(&l->fmt, s.data, s.len);
}

static bool put(Literal *l, const char *s) {
    return rdc_fmt_bytes(&l->fmt, s, strlen(s));
}

static bool too_deep(Literal *l) {
    l->status = RDC_LITERAL_DEPTH;
    return false;
}

/* A nested rejection replaces the entire partial literal. */
static bool reject(Literal *l, const char *message) {
    l->fmt.text.len = 0;
    l->status = RDC_LITERAL_REJECTED;
    put(l, message);
    return false;
}

/* The REPL executes locally. Probe the same strtod conversion and error
 * conditions as parse_f64_str in rodeo_rt.c before emitting a restore call. */
static bool parses_exactly(const char *s, const double *expected) {
    int saved = errno;
    errno = 0;
    char *end;
    double actual = strtod(s, &end);
    bool match = !errno && end != s && !*end && !memcmp(&actual, expected, sizeof actual);
    errno = saved;
    return match;
}

static bool floating(Literal *l, const double *value) {
    /* Inspect the wire bits before doing any arithmetic on a signaling NaN. */
    uint64_t bits;
    memcpy(&bits, value, sizeof bits);
    if (((bits >> 52) & 0x7ff) != 0x7ff) return rdc_fmt_floating(&l->fmt, *value);

    bool negative = (bits >> 63) != 0;
    uint64_t fraction = bits & UINT64_C(0xfffffffffffff);
    if (fraction && !(fraction & (UINT64_C(1) << 51)))
        return reject(l, "cannot restore a signaling NaN from an f64 snapshot");
    const char *s = fraction ? (negative ? "-nan" : "nan") : (negative ? "-inf" : "inf");
    char tagged[sizeof "-nan(0xfffffffffffff)"];
    bool exact = parses_exactly(s, value);
    /* Payload interpretation is libc-specific. Only use a tagged spelling
     * when this host reproduces the required bits from that spelling. */
    if (!exact && fraction) {
        int n = snprintf(tagged, sizeof tagged, "%s(0x%" PRIx64 ")", s, fraction);
        if (n < 0 || (size_t)n >= sizeof tagged) {
            l->status = RDC_LITERAL_NUMBER_ERROR;
            return false;
        }
        s = tagged;
        exact = parses_exactly(s, value);
    }
    if (!exact) return reject(l, "cannot restore this nonfinite f64 exactly on this host");
    return put(l, "f64.parse(\"") && put(l, s) && put(l, "\")?");
}

static bool mismatch(Literal *l, const RdcTy *ty) {
    reject(l, "cannot restore snapshot value as ");
    size_t n = rdc_ty_display(ty, NULL, 0);
    if (n == SIZE_MAX) {
        l->status = RDC_LITERAL_INVALID;
        return false;
    }
    if (!rdc_fmt_reserve(&l->fmt, n)) return false;
    RdcFormatted *s = &l->fmt.text;
    if (rdc_ty_display(ty, s->data + s->len, n + 1) != n)
        l->status = RDC_LITERAL_INVALID;
    else s->len += n;
    return false;
}

/* Check depth before using the semantic type display routine on a mismatch. */
static bool valid_type(Literal *l, const RdcTy *t, unsigned depth) {
    if (!t) return false;
    if (depth > RDC_SNAP_MAX_DEPTH) return too_deep(l);
    switch (t->kind) {
        case RDC_TY_LIST: case RDC_TY_RESULT: case RDC_TY_HANDLE:
            return valid_type(l, t->as.inner, depth + 1);
        case RDC_TY_MAP:
            return valid_type(l, t->as.map.key, depth + 1) &&
                   valid_type(l, t->as.map.value, depth + 1);
        case RDC_TY_FN:
            if (t->as.fn.count && (!t->as.fn.params ||
                t->as.fn.count > SIZE_MAX / sizeof(RdcTy))) return false;
            for (size_t i = 0; i < t->as.fn.count; i++)
                if (!valid_type(l, &t->as.fn.params[i], depth + 1)) return false;
            return valid_type(l, t->as.fn.ret, depth + 1);
        case RDC_TY_STRUCT: case RDC_TY_ENUM:
            return !t->as.name.len || t->as.name.data;
        default: return t->kind >= RDC_TY_I64 && t->kind <= RDC_TY_UNKNOWN;
    }
}

static RdcTyKind builtin(RdcText name, RdcText field) {
    if (IS(name, "Error") && (IS(field, "msg") || IS(field, "code"))) return RDC_TY_STR;
    if (IS(name, "fs.Entry")) {
        if (IS(field, "path")) return RDC_TY_STR;
        if (IS(field, "is_file") || IS(field, "is_dir")) return RDC_TY_BOOL;
        if (IS(field, "size")) return RDC_TY_I64;
    }
    if (IS(name, "proc.Output")) {
        if (IS(field, "stdout") || IS(field, "stderr")) return RDC_TY_STR;
        if (IS(field, "status")) return RDC_TY_I64;
    }
    if (IS(name, "http.Response")) {
        if (IS(field, "status")) return RDC_TY_I64;
        if (IS(field, "body")) return RDC_TY_STR;
        if (IS(field, "ok")) return RDC_TY_BOOL;
    }
    return RDC_TY_UNKNOWN;
}

static RdcTyKind named(const RdcItem *items, RdcText name) {
    if (IS(name, "i64")) return RDC_TY_I64;
    if (IS(name, "f64")) return RDC_TY_F64;
    if (IS(name, "bool")) return RDC_TY_BOOL;
    if (IS(name, "str")) return RDC_TY_STR;
    if (IS(name, "void")) return RDC_TY_VOID;
    if (IS(name, "Duration")) return RDC_TY_DURATION;
    if (IS(name, "Error")) return RDC_TY_ERROR;
    if (IS(name, "task.Handle")) return RDC_TY_HANDLE;
    for (const RdcItem *it = items; it; it = it->next)
        if (it->kind == RDC_ITEM_ENUM && equal(it->name->as.text, name)) return RDC_TY_ENUM;
    return RDC_TY_STRUCT;
}

/* Resolve one declaration field as snap::resolve_named does, independently
 * of the checker. Keep qualified names and child types until that field ends. */
static const RdcTy *resolve(Literal *l, const RdcType *t, Temp **temps, unsigned depth) {
    static const RdcTy unknown = {.kind = RDC_TY_UNKNOWN};
    if (!t) return NULL;
    if (depth > RDC_SNAP_MAX_DEPTH) {
        too_deep(l);
        return NULL;
    }
    RdcText name = {0}, member = {0};
    size_t extra = 0;
    if (t->kind == RDC_TYPE_NAMED) {
        name = t->range.first->as.text;
        if (t->member) {
            member = t->member->as.text;
            if (name.len >= SIZE_MAX - member.len) goto oom;
            extra = name.len + 1 + member.len;
        }
    }
    if (extra > SIZE_MAX - sizeof(Temp)) goto oom;
    Temp *node = malloc(sizeof *node + extra);
    if (!node) goto oom;
    node->next = *temps;
    *temps = node;
    RdcTy *ty = &node->ty;
    switch (t->kind) {
        case RDC_TYPE_NAMED:
            if (extra) {
                memcpy(node->name, name.data, name.len);
                node->name[name.len] = '.';
                memcpy(node->name + name.len + 1, member.data, member.len);
                name = (RdcText){node->name, extra};
            }
            ty->kind = named(l->items, name);
            if (ty->kind == RDC_TY_STRUCT || ty->kind == RDC_TY_ENUM) ty->as.name = name;
            if (ty->kind != RDC_TY_HANDLE) return ty;
            ty->as.inner = t->children ? resolve(l, t->children, temps, depth + 1) : &unknown;
            return ty->as.inner ? ty : NULL;
        case RDC_TYPE_LIST: case RDC_TYPE_RESULT:
            ty->kind = t->kind == RDC_TYPE_LIST ? RDC_TY_LIST : RDC_TY_RESULT;
            ty->as.inner = resolve(l, t->children, temps, depth + 1);
            return ty->as.inner ? ty : NULL;
        case RDC_TYPE_MAP:
            ty->kind = RDC_TY_MAP;
            ty->as.map.key = resolve(l, t->children, temps, depth + 1);
            if (!ty->as.map.key) return NULL;
            ty->as.map.value = resolve(l, t->children->next, temps, depth + 1);
            return ty->as.map.value ? ty : NULL;
    }
    return NULL;
oom:
    l->status = RDC_LITERAL_NO_MEMORY;
    return NULL;
}

static bool literal(Literal *l, const RdcSnapVal *v, const RdcTy *ty, unsigned depth);

static bool field_value(Literal *l, RdcText name, const RdcSnapVal *v, const RdcType *ast,
                        RdcTyKind fallback, unsigned depth) {
    if (!append(l, name) || !put(l, ": ")) return false;
    Temp *temps = NULL;
    RdcTy base = {.kind = fallback};
    const RdcTy *ty = ast ? resolve(l, ast, &temps, 1) : &base;
    bool ok = ty && literal(l, v, ty, depth);
    while (temps) {
        Temp *next = temps->next;
        free(temps);
        temps = next;
    }
    return ok;
}

static const RdcType *field_type(const RdcItem *items, RdcText name, RdcText field) {
    for (const RdcItem *it = items; it; it = it->next) {
        if (it->kind != RDC_ITEM_STRUCT || !equal(it->name->as.text, name)) continue;
        for (const RdcField *f = it->as.fields; f; f = f->next)
            if (equal(f->name->as.text, field)) return f->type;
    }
    return NULL;
}

static const RdcField *payload(const RdcItem *items, RdcText name, RdcText variant) {
    for (const RdcItem *it = items; it; it = it->next) {
        if (it->kind != RDC_ITEM_ENUM || !equal(it->name->as.text, name)) continue;
        for (const RdcVariant *v = it->as.variants; v; v = v->next)
            if (equal(v->name->as.text, variant)) return v->payload;
    }
    return NULL;
}

static bool structure(Literal *l, const RdcSnapVal *v, RdcText name, unsigned depth) {
    if (!append(l, name) || !put(l, " { ")) return false;
    for (size_t i = 0; i < v->as.record.count; i++) {
        const RdcSnapField *f = &v->as.record.fields[i];
        const RdcType *ast = field_type(l->items, name, f->name);
        if (i && !put(l, ", ")) return false;
        if (!field_value(l, f->name, &f->value, ast, builtin(name, f->name), depth + 1))
            return false;
    }
    return put(l, " }");
}

static bool variant(Literal *l, const RdcSnapVal *v, RdcText name, unsigned depth) {
    const RdcField *args = payload(l->items, name, v->as.record.name);
    if (!append(l, v->as.record.name)) return false;
    if (!args) return true;
    if (!put(l, "(")) return false;
    const RdcSnapField *fields = v->as.record.fields;
    size_t count = v->as.record.count;
    bool single = !args->next && count == 1 && IS(fields[0].name, "payload");
    for (const RdcField *p = args; p; p = p->next) {
        RdcText key = p->name->as.text;
        size_t i = 0;
        while (i < count && !single && !equal(fields[i].name, key)) i++;
        if (i == count) {
            reject(l, "missing enum field `");
            if (append(l, key)) put(l, "`");
            return false;
        }
        if (p != args && !put(l, ", ")) return false;
        if (!field_value(l, key, &fields[i].value, p->type, RDC_TY_UNKNOWN, depth + 1))
            return false;
    }
    return put(l, ")");
}

static bool list(Literal *l, const RdcSnapVal *v, const RdcTy *inner, unsigned depth) {
    if (v->as.list.count && (!v->as.list.items ||
        v->as.list.count > SIZE_MAX / sizeof(RdcSnapVal))) return false;
    if (!put(l, "[")) return false;
    for (size_t i = 0; i < v->as.list.count; i++) {
        if (i && !put(l, ", ")) return false;
        if (!literal(l, &v->as.list.items[i], inner, depth + 1)) return false;
    }
    return put(l, "]");
}

/* Unary minus is a separate token. The magnitude of INT64_MIN cannot be
 * lexed as an i64, but both operands of this subtraction fit. */
static bool integer(Literal *l, int64_t value) {
    if (value == INT64_MIN) return put(l, "(-9223372036854775807 - 1)");
    return rdc_fmt_integer(&l->fmt, value);
}

static bool map(Literal *l, const RdcSnapVal *v, const RdcTy *ty, unsigned depth) {
    if (v->as.map.count && (!v->as.map.entries ||
        v->as.map.count > SIZE_MAX / sizeof(RdcSnapEntry))) return false;
    if (!put(l, "{")) return false;
    for (size_t i = 0; i < v->as.map.count; i++) {
        const RdcSnapEntry *e = &v->as.map.entries[i];
        if (i && !put(l, ", ")) return false;
        if (e->key.is_str && ty->as.map.key->kind == RDC_TY_STR) {
            if (!rdc_fmt_quoted(&l->fmt, e->key.as.str, true)) return false;
        } else if (!e->key.is_str && ty->as.map.key->kind == RDC_TY_I64) {
            if (!integer(l, e->key.as.integer)) return false;
        } else return reject(l, "map key type mismatch in snapshot");
        if (!put(l, ": ") || !literal(l, &e->value, ty->as.map.value, depth + 1))
            return false;
    }
    return put(l, "}");
}

static bool literal(Literal *l, const RdcSnapVal *v, const RdcTy *ty, unsigned depth) {
    if (!v) return false;
    if (depth > RDC_SNAP_MAX_DEPTH) return too_deep(l);
    if ((v->kind == RDC_SNAP_STRUCT || v->kind == RDC_SNAP_ENUM) &&
        v->as.record.count && (!v->as.record.fields ||
        v->as.record.count > SIZE_MAX / sizeof(RdcSnapField))) return false;
    switch (ty->kind) {
        case RDC_TY_I64:
            if (v->kind == RDC_SNAP_I64) return integer(l, v->as.integer);
            break;
        case RDC_TY_F64:
            if (v->kind == RDC_SNAP_F64) return floating(l, &v->as.floating);
            break;
        case RDC_TY_BOOL:
            if (v->kind == RDC_SNAP_BOOL) return put(l, v->as.boolean ? "true" : "false");
            break;
        case RDC_TY_STR:
            if (v->kind == RDC_SNAP_STR) return rdc_fmt_quoted(&l->fmt, v->as.str, true);
            break;
        case RDC_TY_DURATION:
            if (v->kind == RDC_SNAP_DUR)
                return rdc_fmt_integer(&l->fmt, v->as.integer) && put(l, "ms");
            break;
        case RDC_TY_LIST:
            if (v->kind == RDC_SNAP_LIST) return list(l, v, ty->as.inner, depth);
            break;
        case RDC_TY_MAP:
            if (v->kind == RDC_SNAP_MAP) return map(l, v, ty, depth);
            break;
        case RDC_TY_STRUCT: case RDC_TY_ERROR:
            if (v->kind == RDC_SNAP_STRUCT)
                return structure(l, v, ty->kind == RDC_TY_ERROR ? TEXT("Error") : ty->as.name,
                                 depth);
            break;
        case RDC_TY_ENUM:
            if (v->kind == RDC_SNAP_ENUM) return variant(l, v, ty->as.name, depth);
            break;
        case RDC_TY_RESULT:
            if (v->kind == RDC_SNAP_OK)
                return put(l, "Ok(value: ") && literal(l, v->as.inner, ty->as.inner, depth + 1)
                       && put(l, ")");
            if (v->kind == RDC_SNAP_ERR || v->kind == RDC_SNAP_STRUCT) {
                /* The implicit Error record has no additional wire tag. */
                const RdcSnapVal *err = v->kind == RDC_SNAP_ERR ? v->as.inner : v;
                const RdcTy error = {.kind = RDC_TY_ERROR};
                return put(l, "Err(error: ") && literal(l, err, &error, depth) && put(l, ")");
            }
            break;
        case RDC_TY_HANDLE:
            return reject(l, "task.Handle values do not persist across REPL inputs");
        case RDC_TY_VOID: case RDC_TY_UNKNOWN: case RDC_TY_FN:
            break;
    }
    return mismatch(l, ty);
}

RdcLiteralStatus rdc_literal_of(const RdcSnapVal *value, const RdcTy *type,
                                const RdcItem *items, RdcFormatted *out) {
    if (!out) return RDC_LITERAL_INVALID;
    *out = (RdcFormatted){0};
    Literal l = {.items = items, .status = RDC_LITERAL_INVALID};
    if (!valid_type(&l, type, 1)) return l.status;
    if (literal(&l, value, type, 1)) {
        if (rdc_fmt_reserve(&l.fmt, 0)) {
            l.fmt.text.data[l.fmt.text.len] = '\0';
            l.status = RDC_LITERAL_OK;
        }
    }
    if (l.fmt.error == RDC_FMT_NO_MEMORY) l.status = RDC_LITERAL_NO_MEMORY;
    if (l.fmt.error == RDC_FMT_NUMBER_ERROR) l.status = RDC_LITERAL_NUMBER_ERROR;
    if (l.status == RDC_LITERAL_OK || l.status == RDC_LITERAL_REJECTED)
        *out = l.fmt.text;
    else rdc_formatted_free(&l.fmt.text);
    return l.status;
}
