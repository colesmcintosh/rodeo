#include "json_codegen.h"

#include <limits.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MAX_DEPTH = 256, MAX_DESCRIPTOR = 8 * 1024 * 1024 };

typedef struct {
    char *data;
    size_t len, capacity;
    bool descriptor;
} Buffer;

typedef struct Entry {
    struct Entry *previous;
    size_t id;
    char name[sizeof "rd_jp_4294967295"];
    char *key;
} Entry;

struct RdcJsonCodegen {
    const RdcItem *items;
    Entry *last;
    size_t count;
    Buffer protos, defs;
    RdcJsonStatus status;
};

RdcJsonCodegen *rdc_json_codegen_new(const RdcItem *items) {
    RdcJsonCodegen *g = malloc(sizeof *g);
    if (g) *g = (RdcJsonCodegen){.items = items};
    return g;
}

static void discard_after(RdcJsonCodegen *g, const Entry *mark) {
    while (g->last != mark) {
        Entry *e = g->last;
        g->last = e->previous;
        g->count--;
        free(e->key);
        free(e);
    }
}

void rdc_json_codegen_free(RdcJsonCodegen *g) {
    if (!g) return;
    discard_after(g, NULL);
    free(g->protos.data);
    free(g->defs.data);
    free(g);
}

RdcText rdc_json_prototypes(const RdcJsonCodegen *g) {
    return (RdcText){g->protos.data, g->protos.len};
}

RdcText rdc_json_definitions(const RdcJsonCodegen *g) {
    return (RdcText){g->defs.data, g->defs.len};
}

static void truncate_buffer(Buffer *b, size_t len) {
    b->len = len;
    if (b->data) b->data[len] = '\0';
}

static bool reserve(RdcJsonCodegen *g, Buffer *b, size_t extra) {
    if (extra >= SIZE_MAX - b->len || (b->descriptor && extra > MAX_DESCRIPTOR - b->len)) {
        g->status = RDC_JSON_LIMIT;
        return false;
    }
    size_t needed = b->len + extra + 1;
    if (needed <= b->capacity) return true;
    size_t cap = b->capacity ? b->capacity : 64;
    while (cap < needed) cap = cap > SIZE_MAX / 2 ? needed : cap * 2;
    char *data = realloc(b->data, cap);
    if (!data) {
        g->status = RDC_JSON_NO_MEMORY;
        return false;
    }
    b->data = data;
    b->capacity = cap;
    return true;
}

static void append(RdcJsonCodegen *g, Buffer *b, const char *s) {
    if (g->status != RDC_JSON_OK) return;
    size_t n = strlen(s);
    if (!reserve(g, b, n)) return;
    memcpy(b->data + b->len, s, n + 1);
    b->len += n;
}

static void format(RdcJsonCodegen *g, Buffer *b, const char *fmt, ...) {
    if (g->status != RDC_JSON_OK) return;
    va_list args, copy;
    va_start(args, fmt);
    va_copy(copy, args);
    int n = vsnprintf(NULL, 0, fmt, copy);
    va_end(copy);
    if (n < 0) g->status = RDC_JSON_LIMIT;
    else if (reserve(g, b, (size_t)n)) {
        int written = vsnprintf(b->data + b->len, (size_t)n + 1, fmt, args);
        if (written == n) b->len += (size_t)n;
        else g->status = RDC_JSON_LIMIT;
    }
    va_end(args);
}

static RdcText text(const char *s) {
    return (RdcText){s, strlen(s)};
}

static bool same(RdcText a, RdcText b) {
    return a.len == b.len && !memcmp(a.data, b.data, a.len);
}

/* Only lexer identifiers, never string literal bytes, enter generated C
 * quotes. Check the ASCII grammar before using length-limited formatting. */
static bool identifier(const RdcToken *t) {
    if (!t || t->kind != RDC_IDENT || !t->as.text.data || !t->as.text.len ||
        t->as.text.len > INT_MAX) return false;
    for (size_t i = 0; i < t->as.text.len; i++) {
        char c = t->as.text.data[i];
        if (c != '_' && !(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') &&
            !(i && c >= '0' && c <= '9')) return false;
    }
    return true;
}

typedef struct {
    const char *name;
    const RdcType *type;
} BuiltinField;

/* Use the same named-type and field lookup rules for builtins and user
 * declarations. Even a scalar name can be present in the struct table. */
static const RdcToken str_name = {.kind = RDC_IDENT, .as.text = {"str", 3}};
static const RdcToken bool_name = {.kind = RDC_IDENT, .as.text = {"bool", 4}};
static const RdcToken i64_name = {.kind = RDC_IDENT, .as.text = {"i64", 3}};
static const RdcType str_type = {.kind = RDC_TYPE_NAMED, .range = {&str_name, &str_name}};
static const RdcType bool_type = {.kind = RDC_TYPE_NAMED, .range = {&bool_name, &bool_name}};
static const RdcType i64_type = {.kind = RDC_TYPE_NAMED, .range = {&i64_name, &i64_name}};

static const struct {
    const char *name;
    BuiltinField fields[5];
} builtins[] = {
    {"Error", {{"msg", &str_type}, {"code", &str_type}}},
    {"fs.Entry", {{"path", &str_type}, {"is_file", &bool_type},
                  {"is_dir", &bool_type}, {"size", &i64_type}}},
    {"proc.Output", {{"stdout", &str_type}, {"stderr", &str_type}, {"status", &i64_type}}},
    {"http.Response", {{"status", &i64_type}, {"body", &str_type}, {"ok", &bool_type}}}
};

typedef struct {
    RdcText name;
    const RdcField *fields;
    const BuiltinField *builtin;
} Record;

typedef struct {
    RdcText name;
    const RdcType *type;
} Field;

static bool next_field(Record *r, Field *out) {
    if (r->fields) {
        const RdcField *f = r->fields;
        *out = (Field){.name = f->name->as.text, .type = f->type};
        r->fields = f->next;
    } else if (r->builtin && r->builtin->name) {
        *out = (Field){.name = text(r->builtin->name), .type = r->builtin->type};
        r->builtin++;
    } else return false;
    return true;
}

static bool named(const RdcType *type, const char *full) {
    RdcText name = type->range.first->as.text;
    if (!type->member) return same(name, text(full));
    const char *dot = strchr(full, '.');
    return dot && same(name, (RdcText){full, (size_t)(dot - full)}) &&
           same(type->member->as.text, text(dot + 1));
}

/* Like Gen::collect, the last user struct of a given name wins. */
static Record record(const RdcJsonCodegen *g, const RdcType *type) {
    Record r = {0};
    if (!type->member) {
        RdcText name = type->range.first->as.text;
        for (const RdcItem *it = g->items; it; it = it->next)
            if (it->kind == RDC_ITEM_STRUCT && same(it->name->as.text, name))
                r = (Record){.name = name, .fields = it->as.fields};
        if (r.name.data) return r;
    }
    for (size_t i = 0; i < sizeof builtins / sizeof *builtins; i++)
        if (named(type, builtins[i].name))
            return (Record){.name = text(builtins[i].name), .builtin = builtins[i].fields};
    return r;
}

static const char *scalar(const RdcType *type) {
    if (type->kind != RDC_TYPE_NAMED) return NULL;
    if (named(type, "i64")) return "i64";
    if (named(type, "f64")) return "f64";
    if (named(type, "bool")) return "bool";
    if (named(type, "str")) return "str";
    return NULL;
}

/* Expand the descriptor before reserving any parser IDs. Track the current
 * path, not a visited set: a shared field type can occur in many branches. */
static void type_desc(RdcJsonCodegen *g, Buffer *b, const RdcType *type,
                      const RdcType **path, size_t depth) {
    if (g->status != RDC_JSON_OK) return;
    if (!type) {
        g->status = RDC_JSON_INVALID_TYPE;
        return;
    }
    for (size_t i = 0; i < depth; i++) {
        if (path[i] == type) {
            g->status = RDC_JSON_RECURSIVE_TYPE;
            return;
        }
    }
    if (depth == MAX_DEPTH) {
        g->status = RDC_JSON_LIMIT;
        return;
    }
    path[depth++] = type;
    switch (type->kind) {
        case RDC_TYPE_RESULT:
            type_desc(g, b, type->children, path, depth);
            return;
        case RDC_TYPE_LIST:
            append(g, b, "[");
            type_desc(g, b, type->children, path, depth);
            append(g, b, "]");
            return;
        case RDC_TYPE_MAP:
            append(g, b, "{str:");
            type_desc(g, b, type->children ? type->children->next : NULL, path, depth);
            append(g, b, "}");
            return;
        case RDC_TYPE_NAMED:
            break;
        default:
            g->status = RDC_JSON_INVALID_TYPE;
            return;
    }
    if (!identifier(type->range.first) || (type->member && !identifier(type->member))) {
        g->status = RDC_JSON_INVALID_TYPE;
        return;
    }
    Record r = record(g, type);
    if (!r.name.data) {
        RdcText name = type->range.first->as.text;
        format(g, b, "%.*s", (int)name.len, name.data);
        if (type->member) {
            RdcText member = type->member->as.text;
            format(g, b, ".%.*s", (int)member.len, member.data);
        }
        return;
    }
    format(g, b, "struct:%.*s:(", (int)r.name.len, r.name.data);
    bool first = true;
    Field f;
    while (g->status == RDC_JSON_OK) {
        if (r.fields && !identifier(r.fields->name)) {
            g->status = RDC_JSON_INVALID_TYPE;
            return;
        }
        if (!next_field(&r, &f)) break;
        format(g, b, "%s%.*s=", first ? "" : ";", (int)f.name.len, f.name.data);
        first = false;
        type_desc(g, b, f.type, path, depth);
    }
    append(g, b, ")");
}

static const Entry *ensure_parser(RdcJsonCodegen *g, const RdcType *type);

static const RdcType *unwrap(const RdcType *t) {
    while (t->kind == RDC_TYPE_RESULT) t = t->children;
    return t;
}

/* Child primitives call the runtime directly. Non-primitives use the inner
 * parser so the caller's cursor, path and error state stay in the same j. */
static void read_expr(RdcJsonCodegen *g, Buffer *out, const RdcType *type) {
    if (g->status != RDC_JSON_OK) return;
    type = unwrap(type);
    const char *primitive = scalar(type);
    if (primitive) {
        format(g, out, "rd_json_read_%s(j)", primitive);
    } else {
        const Entry *child = ensure_parser(g, type);
        if (child) format(g, out, "rd_jpi_%zu(j)", child->id);
    }
}

static void emit_list(RdcJsonCodegen *g, Buffer *out, const RdcType *element) {
    append(g, out,
        "    if (!rd_json_take(j, '[')) { rd_json_fail(j, \"array\"); return rd_void(); }\n"
        "    RdVal list = rd_list_new();\n"
        "    rd_json_ws(j);\n"
        "    if (*j->p == ']') { j->p++; return list; }\n"
        "    int64_t _ji = 0;\n"
        "    for (;;) {\n"
        "        rd_json_path_index(j, _ji);\n"
        "        RdVal item = ");
    read_expr(g, out, element);
    append(g, out,
        ";\n"
        "        rd_json_path_pop(j);\n"
        "        if (j->err) return rd_void();\n"
        "        rd_list_push(list, item);\n"
        "        _ji++;\n"
        "        rd_json_ws(j);\n"
        "        if (*j->p == ',') { j->p++; continue; }\n"
        "        if (*j->p == ']') { j->p++; return list; }\n"
        "        j->err = \"expected `,` or `]` in JSON array\";\n"
        "        return rd_void();\n"
        "    }\n");
}

static void emit_map(RdcJsonCodegen *g, Buffer *out, const RdcType *value) {
    append(g, out,
        "    if (!rd_json_take(j, '{')) { rd_json_fail(j, \"object\"); return rd_void(); }\n"
        "    RdVal map = rd_map_new();\n"
        "    rd_json_ws(j);\n"
        "    if (*j->p != '}') {\n"
        "        for (;;) {\n"
        "            RdVal key = rd_json_read_str(j);\n"
        "            if (j->err) return rd_void();\n"
        "            if (!rd_json_take(j, ':')) { j->err = \"expected `:` in JSON object\"; return rd_void(); }\n"
        "            rd_json_path_field(j, key.as.s.ptr, key.as.s.len);\n"
        "            RdVal val = ");
    read_expr(g, out, value);
    append(g, out,
        ";\n"
        "            rd_json_path_pop(j);\n"
        "            if (j->err) return rd_void();\n"
        "            rd_map_set(map, key, val);\n"
        "            rd_json_ws(j);\n"
        "            if (*j->p == ',') { j->p++; continue; }\n"
        "            break;\n"
        "        }\n"
        "    }\n"
        "    if (!rd_json_take(j, '}')) { j->err = \"expected `}` in JSON object\"; return rd_void(); }\n"
        "    return map;\n");
}

static void emit_struct(RdcJsonCodegen *g, Buffer *out, Record r) {
    Record cursor = r;
    Field f;
    size_t n = 0;
    while (next_field(&cursor, &f)) n++;
    format(g, out,
        "    if (!rd_json_take(j, '{')) { rd_json_fail(j, \"object\"); return rd_void(); }\n"
        "    RdVal st = rd_struct_new(\"%.*s\", %zu);\n", (int)r.name.len, r.name.data, n);
    cursor = r;
    for (size_t i = 0; next_field(&cursor, &f); i++) {
        format(g, out,
            "    rd_struct_set(st, %zu, \"%.*s\", rd_void());\n"
            "    int seen_%zu = 0;\n", i, (int)f.name.len, f.name.data, i);
    }
    append(g, out,
        "    rd_json_ws(j);\n"
        "    if (*j->p != '}') {\n"
        "        for (;;) {\n"
        "            const char *k = NULL; int64_t kn = 0;\n"
        "            if (!rd_json_read_key(j, &k, &kn)) return rd_void();\n"
        "            if (!rd_json_take(j, ':')) { j->err = \"expected `:` in JSON object\"; return rd_void(); }\n");
    cursor = r;
    for (size_t i = 0; next_field(&cursor, &f); i++) {
        RdcText name = f.name;
        format(g, out,
            "            %s (kn == %zu && memcmp(k, \"%.*s\", %zu) == 0) {\n"
            "                rd_json_path_field(j, \"%.*s\", %zu);\n"
            "                RdVal fv = ",
            i ? "else if" : "if", name.len, (int)name.len, name.data, name.len,
            (int)name.len, name.data, name.len);
        read_expr(g, out, f.type);
        format(g, out,
            ";\n"
            "                rd_json_path_pop(j);\n"
            "                if (j->err) return rd_void();\n"
            "                if (fv.tag == RD_NULL) { rd_json_fail_got(j, \"value\", \"null\"); return rd_void(); }\n"
            "                rd_struct_set(st, %zu, \"%.*s\", fv);\n"
            "                seen_%zu = 1;\n"
            "            }\n", i, (int)name.len, name.data, i);
    }
    if (n == 0) append(g, out, "            rd_json_skip_value(j);\n");
    else append(g, out,
        "            else {\n"
        "                rd_json_skip_value(j);\n"
        "                if (j->err) return rd_void();\n"
        "            }\n");
    append(g, out,
        "            rd_json_ws(j);\n"
        "            if (*j->p == ',') { j->p++; continue; }\n"
        "            break;\n"
        "        }\n"
        "    }\n"
        "    if (!rd_json_take(j, '}')) { j->err = \"expected `}` in JSON object\"; return rd_void(); }\n");
    cursor = r;
    for (size_t i = 0; next_field(&cursor, &f); i++) {
        format(g, out,
            "    if (!seen_%zu) { rd_json_fail_missing(j, \"%.*s\", %zu); return rd_void(); }\n",
            i, (int)f.name.len, f.name.data, f.name.len);
    }
    append(g, out, "    return st;\n");
}

static void emit_inner(RdcJsonCodegen *g, Buffer *out, const RdcType *type, const char *desc) {
    type = unwrap(type);
    if (type->kind == RDC_TYPE_LIST) emit_list(g, out, type->children);
    else if (type->kind == RDC_TYPE_MAP) emit_map(g, out, type->children->next);
    else if (scalar(type)) format(g, out, "    return rd_json_read_%s(j);\n", scalar(type));
    else {
        Record r = record(g, type);
        if (r.name.data) emit_struct(g, out, r);
        else format(g, out, "    return rd_json_read_desc(j, \"%s\");\n", desc);
    }
}

static char *descriptor(RdcJsonCodegen *g, const RdcType *type) {
    const RdcType *path[MAX_DEPTH];
    Buffer key = {.descriptor = true};
    type_desc(g, &key, type, path, 0);
    if (g->status == RDC_JSON_OK) return key.data;
    free(key.data);
    return NULL;
}

static const Entry *ensure_parser(RdcJsonCodegen *g, const RdcType *type) {
    char *key = descriptor(g, type);
    if (!key) return NULL;
    for (const Entry *e = g->last; e; e = e->previous) {
        if (!strcmp(key, e->key)) {
            free(key);
            return e;
        }
    }
    if (g->count >= UINT32_MAX) {
        g->status = RDC_JSON_LIMIT;
        free(key);
        return NULL;
    }
    Entry *e = malloc(sizeof *e);
    if (!e) {
        g->status = RDC_JSON_NO_MEMORY;
        free(key);
        return NULL;
    }
    size_t id = g->count++;
    *e = (Entry){.previous = g->last, .id = id, .key = key};
    g->last = e;
    snprintf(e->name, sizeof e->name, "rd_jp_%zu", id);
    /* Reserve IDs and emit declarations before requesting children. Their
     * definitions precede this one, so build the parent in a local buffer. */
    format(g, &g->protos,
        "static RdVal rd_jp_%zu(RdVal s);\n"
        "static RdVal rd_jpi_%zu(RdJson *j);\n", id, id);
    Buffer body = {0};
    if (g->status == RDC_JSON_OK) emit_inner(g, &body, type, key);
    if (g->status == RDC_JSON_OK) {
        format(g, &g->defs, "static RdVal rd_jpi_%zu(RdJson *j) {\n", id);
        append(g, &g->defs, body.data);
        format(g, &g->defs,
            "}\n\n"
            "static RdVal rd_jp_%zu(RdVal s) {\n"
            "    RdJson j;\n"
            "    rd_json_init(&j, s);\n"
            "    RdVal v = rd_jpi_%zu(&j);\n"
            "    if (j.err) return rd_json_finish(&j, v);\n"
            "    return rd_json_finish(&j, v);\n"
            "}\n\n", id, id);
    }
    free(body.data);
    return g->status == RDC_JSON_OK ? e : NULL;
}

RdcJsonStatus rdc_json_codegen_request(RdcJsonCodegen *g, const RdcType *type,
                                       RdcJsonParser *out) {
    *out = (RdcJsonParser){0};
    const Entry *mark = g->last;
    size_t protos = g->protos.len, defs = g->defs.len;
    g->status = RDC_JSON_OK;
    const Entry *e = ensure_parser(g, type);
    if (!e) {
        discard_after(g, mark);
        truncate_buffer(&g->protos, protos);
        truncate_buffer(&g->defs, defs);
        return g->status;
    }
    *out = (RdcJsonParser){e->name, e->key};
    return RDC_JSON_OK;
}
