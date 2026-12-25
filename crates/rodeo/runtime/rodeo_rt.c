#include "rodeo_rt.h"

#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <time.h>

static char *arena = NULL;
static size_t arena_cap = 0;
static size_t arena_len = 0;
static int g_argc = 0;
static char **g_argv = NULL;

void rd_init(int argc, char **argv) {
    g_argc = argc;
    g_argv = argv;
    arena_cap = 1024 * 1024;
    arena = (char *)malloc(arena_cap);
    if (!arena) {
        fprintf(stderr, "error: out of memory\n");
        exit(1);
    }
}

void *rd_alloc(size_t n) {
    n = (n + 7u) & ~7u;
    if (arena_len + n > arena_cap) {
        size_t next = arena_cap * 2;
        while (next < arena_len + n) next *= 2;
        char *grown = (char *)realloc(arena, next);
        if (!grown) {
            fprintf(stderr, "error: out of memory\n");
            exit(1);
        }
        arena = grown;
        arena_cap = next;
    }
    void *p = arena + arena_len;
    arena_len += n;
    memset(p, 0, n);
    return p;
}

void rd_abort(const char *msg) {
    fprintf(stderr, "error: %s\n", msg);
    exit(1);
}

static RdStr str_copy(const char *s, int64_t len) {
    char *p = (char *)rd_alloc((size_t)len + 1);
    if (len > 0) memcpy(p, s, (size_t)len);
    p[len] = 0;
    RdStr out = {p, len};
    return out;
}

RdVal rd_void(void) { RdVal v; v.tag = RD_VOID; v.as.i = 0; return v; }
RdVal rd_i64(int64_t x) { RdVal v; v.tag = RD_I64; v.as.i = x; return v; }
RdVal rd_f64(double x) { RdVal v; v.tag = RD_F64; v.as.f = x; return v; }
RdVal rd_bool(int x) { RdVal v; v.tag = RD_BOOL; v.as.b = x ? 1 : 0; return v; }
RdVal rd_dur(int64_t ms) { RdVal v; v.tag = RD_DUR; v.as.i = ms; return v; }
RdVal rd_str_lit(const char *s, int64_t len) {
    RdVal v; v.tag = RD_STR; v.as.s = str_copy(s, len); return v;
}

RdVal rd_ok(RdVal inner) {
    RdVal v; v.tag = RD_OK;
    RdStruct *st = (RdStruct *)rd_alloc(sizeof(RdStruct));
    st->type_name = "Ok";
    st->len = 1;
    st->names = (const char **)rd_alloc(sizeof(char *));
    st->fields = (RdVal *)rd_alloc(sizeof(RdVal));
    st->names[0] = "value";
    st->fields[0] = inner;
    v.as.st = st;
    return v;
}

RdVal rd_err(RdVal err) {
    RdVal v; v.tag = RD_ERR;
    v.as.st = err.as.st;
    return v;
}

RdVal rd_error(RdVal msg) {
    RdVal st = rd_struct_new("Error", 2);
    rd_struct_set(st, 0, "msg", rd_str_of(msg));
    rd_struct_set(st, 1, "code", rd_str_lit("error", 5));
    return st;
}

RdStr rd_as_str(RdVal v) {
    if (v.tag != RD_STR) rd_abort("expected str");
    return v.as.s;
}

int64_t rd_as_i64(RdVal v) {
    if (v.tag != RD_I64 && v.tag != RD_DUR) rd_abort("expected i64");
    return v.as.i;
}

int rd_truthy_err(RdVal v) { return v.tag == RD_ERR; }

static void write_str(RdStr s) {
    fwrite(s.ptr, 1, (size_t)s.len, stdout);
}

RdVal rd_print(RdVal v) {
    RdVal s = rd_str_of(v);
    write_str(s.as.s);
    fputc('\n', stdout);
    return rd_void();
}

RdVal rd_str_of(RdVal v) {
    char buf[128];
    switch (v.tag) {
        case RD_STR: return v;
        case RD_I64:
            snprintf(buf, sizeof buf, "%lld", (long long)v.as.i);
            return rd_str_lit(buf, (int64_t)strlen(buf));
        case RD_DUR:
            snprintf(buf, sizeof buf, "%lldms", (long long)v.as.i);
            return rd_str_lit(buf, (int64_t)strlen(buf));
        case RD_F64:
            snprintf(buf, sizeof buf, "%.15g", v.as.f);
            return rd_str_lit(buf, (int64_t)strlen(buf));
        case RD_BOOL:
            return v.as.b ? rd_str_lit("true", 4) : rd_str_lit("false", 5);
        case RD_VOID:
            return rd_str_lit("", 0);
        default:
            rd_abort("cannot convert value to str");
            return rd_void();
    }
}

RdVal rd_concat(RdVal a, RdVal b) {
    RdStr x = rd_as_str(rd_str_of(a));
    RdStr y = rd_as_str(rd_str_of(b));
    char *p = (char *)rd_alloc((size_t)(x.len + y.len) + 1);
    memcpy(p, x.ptr, (size_t)x.len);
    memcpy(p + x.len, y.ptr, (size_t)y.len);
    p[x.len + y.len] = 0;
    RdVal v; v.tag = RD_STR; v.as.s.ptr = p; v.as.s.len = x.len + y.len;
    return v;
}

static void need_num(RdVal a, RdVal b) {
    if (!((a.tag == RD_I64 && b.tag == RD_I64) || (a.tag == RD_F64 && b.tag == RD_F64))) {
        rd_abort("arithmetic needs matching i64 or f64 operands");
    }
}

RdVal rd_add(RdVal a, RdVal b) {
    if (a.tag == RD_STR || b.tag == RD_STR) return rd_concat(a, b);
    need_num(a, b);
    if (a.tag == RD_I64) {
        int64_t r;
        if (__builtin_add_overflow(a.as.i, b.as.i, &r)) rd_abort("integer overflow");
        return rd_i64(r);
    }
    return rd_f64(a.as.f + b.as.f);
}
RdVal rd_sub(RdVal a, RdVal b) {
    need_num(a, b);
    if (a.tag == RD_I64) {
        int64_t r;
        if (__builtin_sub_overflow(a.as.i, b.as.i, &r)) rd_abort("integer overflow");
        return rd_i64(r);
    }
    return rd_f64(a.as.f - b.as.f);
}
RdVal rd_mul(RdVal a, RdVal b) {
    need_num(a, b);
    if (a.tag == RD_I64) {
        int64_t r;
        if (__builtin_mul_overflow(a.as.i, b.as.i, &r)) rd_abort("integer overflow");
        return rd_i64(r);
    }
    return rd_f64(a.as.f * b.as.f);
}
RdVal rd_div(RdVal a, RdVal b) {
    need_num(a, b);
    if (a.tag == RD_I64) {
        if (b.as.i == 0) rd_abort("division by zero");
        return rd_i64(a.as.i / b.as.i);
    }
    if (b.as.f == 0.0) rd_abort("division by zero");
    return rd_f64(a.as.f / b.as.f);
}
RdVal rd_rem(RdVal a, RdVal b) {
    if (a.tag != RD_I64 || b.tag != RD_I64) rd_abort("% needs i64 operands");
    if (b.as.i == 0) rd_abort("division by zero");
    return rd_i64(a.as.i % b.as.i);
}
RdVal rd_neg(RdVal a) {
    if (a.tag == RD_I64) return rd_i64(-a.as.i);
    if (a.tag == RD_F64) return rd_f64(-a.as.f);
    rd_abort("cannot negate value");
    return rd_void();
}
RdVal rd_not(RdVal a) {
    if (a.tag != RD_BOOL) rd_abort("! needs bool");
    return rd_bool(!a.as.b);
}

static int val_eq(RdVal a, RdVal b) {
    if (a.tag != b.tag) return 0;
    switch (a.tag) {
        case RD_I64: case RD_DUR: return a.as.i == b.as.i;
        case RD_F64: return a.as.f == b.as.f;
        case RD_BOOL: return a.as.b == b.as.b;
        case RD_STR: return a.as.s.len == b.as.s.len && memcmp(a.as.s.ptr, b.as.s.ptr, (size_t)a.as.s.len) == 0;
        default: return 0;
    }
}

RdVal rd_eq(RdVal a, RdVal b) { return rd_bool(val_eq(a, b)); }
RdVal rd_ne(RdVal a, RdVal b) { return rd_bool(!val_eq(a, b)); }

static int val_cmp(RdVal a, RdVal b) {
    if (a.tag == RD_I64 && b.tag == RD_I64) return (a.as.i > b.as.i) - (a.as.i < b.as.i);
    if (a.tag == RD_DUR && b.tag == RD_DUR) return (a.as.i > b.as.i) - (a.as.i < b.as.i);
    if (a.tag == RD_F64 && b.tag == RD_F64) return (a.as.f > b.as.f) - (a.as.f < b.as.f);
    if (a.tag == RD_STR && b.tag == RD_STR) {
        int64_t n = a.as.s.len < b.as.s.len ? a.as.s.len : b.as.s.len;
        int c = memcmp(a.as.s.ptr, b.as.s.ptr, (size_t)n);
        if (c != 0) return c;
        return (a.as.s.len > b.as.s.len) - (a.as.s.len < b.as.s.len);
    }
    rd_abort("cannot compare values");
    return 0;
}

RdVal rd_lt(RdVal a, RdVal b) { return rd_bool(val_cmp(a, b) < 0); }
RdVal rd_le(RdVal a, RdVal b) { return rd_bool(val_cmp(a, b) <= 0); }
RdVal rd_gt(RdVal a, RdVal b) { return rd_bool(val_cmp(a, b) > 0); }
RdVal rd_ge(RdVal a, RdVal b) { return rd_bool(val_cmp(a, b) >= 0); }
RdVal rd_and(RdVal a, RdVal b) {
    if (a.tag != RD_BOOL || b.tag != RD_BOOL) rd_abort("&& needs bool");
    return rd_bool(a.as.b && b.as.b);
}
RdVal rd_or(RdVal a, RdVal b) {
    if (a.tag != RD_BOOL || b.tag != RD_BOOL) rd_abort("|| needs bool");
    return rd_bool(a.as.b || b.as.b);
}

RdVal rd_list_new(void) {
    RdList *l = (RdList *)rd_alloc(sizeof(RdList));
    RdVal v; v.tag = RD_LIST; v.as.list = l; return v;
}

RdVal rd_list_push(RdVal list, RdVal item) {
    if (list.tag != RD_LIST) rd_abort("push needs a list");
    RdList *l = list.as.list;
    if (l->len == l->cap) {
        int64_t cap = l->cap ? l->cap * 2 : 4;
        RdVal *data = (RdVal *)rd_alloc(sizeof(RdVal) * (size_t)cap);
        if (l->len) memcpy(data, l->data, sizeof(RdVal) * (size_t)l->len);
        l->data = data;
        l->cap = cap;
    }
    l->data[l->len++] = item;
    return rd_void();
}

RdVal rd_list_len(RdVal list) {
    if (list.tag == RD_LIST) return rd_i64(list.as.list->len);
    if (list.tag == RD_STR) return rd_i64(list.as.s.len);
    if (list.tag == RD_MAP) return rd_i64(list.as.map->len);
    rd_abort("len needs a list, map, or str");
    return rd_void();
}

RdVal rd_list_get(RdVal list, RdVal index) {
    if (list.tag != RD_LIST) rd_abort("index needs a list");
    int64_t i = rd_as_i64(index);
    if (i < 0 || i >= list.as.list->len) rd_abort("list index out of bounds");
    return list.as.list->data[i];
}

RdVal rd_list_get_ok(RdVal list, RdVal index) {
    if (list.tag != RD_LIST) rd_abort("get needs a list");
    int64_t i = rd_as_i64(index);
    if (i < 0 || i >= list.as.list->len) return rd_err(rd_error(rd_str_lit("list index out of bounds", 24)));
    return rd_ok(list.as.list->data[i]);
}

RdVal rd_list_slice(RdVal list, RdVal start, RdVal end) {
    if (list.tag == RD_STR) return rd_str_slice(list, start, end);
    if (list.tag != RD_LIST) rd_abort("slice needs a list");
    int64_t a = rd_as_i64(start), b = rd_as_i64(end);
    if (a < 0 || b < a || b > list.as.list->len) rd_abort("list slice out of bounds");
    RdVal out = rd_list_new();
    for (int64_t i = a; i < b; i++) rd_list_push(out, list.as.list->data[i]);
    return out;
}

RdVal rd_list_contains(RdVal list, RdVal item) {
    if (list.tag == RD_STR) return rd_str_contains(list, item);
    if (list.tag != RD_LIST) rd_abort("contains needs a list");
    for (int64_t i = 0; i < list.as.list->len; i++) {
        if (val_eq(list.as.list->data[i], item)) return rd_bool(1);
    }
    return rd_bool(0);
}

RdVal rd_map_new(void) {
    RdMap *m = (RdMap *)rd_alloc(sizeof(RdMap));
    RdVal v; v.tag = RD_MAP; v.as.map = m; return v;
}

static int key_eq(RdMapEntry *e, RdVal key) {
    if (key.tag == RD_STR) return e->key_is_str && e->key_s.len == key.as.s.len && memcmp(e->key_s.ptr, key.as.s.ptr, (size_t)key.as.s.len) == 0;
    if (key.tag == RD_I64) return !e->key_is_str && e->key_i == key.as.i;
    return 0;
}

static int64_t map_find(RdMap *m, RdVal key) {
    for (int64_t i = 0; i < m->len; i++) if (key_eq(&m->data[i], key)) return i;
    return -1;
}

RdVal rd_map_set(RdVal map, RdVal key, RdVal value) {
    if (map.tag != RD_MAP) rd_abort("set needs a map");
    RdMap *m = map.as.map;
    int64_t i = map_find(m, key);
    if (i >= 0) { m->data[i].value = value; return rd_void(); }
    if (m->len == m->cap) {
        int64_t cap = m->cap ? m->cap * 2 : 4;
        RdMapEntry *data = (RdMapEntry *)rd_alloc(sizeof(RdMapEntry) * (size_t)cap);
        if (m->len) memcpy(data, m->data, sizeof(RdMapEntry) * (size_t)m->len);
        m->data = data;
        m->cap = cap;
    }
    RdMapEntry *e = &m->data[m->len++];
    if (key.tag == RD_STR) { e->key_is_str = 1; e->key_s = key.as.s; }
    else if (key.tag == RD_I64) { e->key_is_str = 0; e->key_i = key.as.i; }
    else rd_abort("map key must be str or i64");
    e->value = value;
    return rd_void();
}

RdVal rd_map_get(RdVal map, RdVal key) {
    if (map.tag != RD_MAP) rd_abort("index needs a map");
    int64_t i = map_find(map.as.map, key);
    if (i < 0) rd_abort("missing map key");
    return map.as.map->data[i].value;
}

RdVal rd_map_get_or(RdVal map, RdVal key, RdVal def) {
    if (map.tag != RD_MAP) rd_abort("get_or needs a map");
    int64_t i = map_find(map.as.map, key);
    if (i < 0) return def;
    return map.as.map->data[i].value;
}

RdVal rd_map_has(RdVal map, RdVal key) {
    if (map.tag != RD_MAP) rd_abort("has needs a map");
    return rd_bool(map_find(map.as.map, key) >= 0);
}

RdVal rd_map_keys(RdVal map) {
    if (map.tag != RD_MAP) rd_abort("keys needs a map");
    RdVal out = rd_list_new();
    for (int64_t i = 0; i < map.as.map->len; i++) {
        RdMapEntry *e = &map.as.map->data[i];
        if (e->key_is_str) {
            RdVal k; k.tag = RD_STR; k.as.s = e->key_s;
            rd_list_push(out, k);
        } else {
            rd_list_push(out, rd_i64(e->key_i));
        }
    }
    return out;
}

RdVal rd_map_len(RdVal map) {
    if (map.tag != RD_MAP) rd_abort("len needs a map");
    return rd_i64(map.as.map->len);
}

RdVal rd_struct_new(const char *type_name, int64_t n) {
    RdStruct *st = (RdStruct *)rd_alloc(sizeof(RdStruct));
    st->type_name = type_name;
    st->len = n;
    st->names = (const char **)rd_alloc(sizeof(char *) * (size_t)n);
    st->fields = (RdVal *)rd_alloc(sizeof(RdVal) * (size_t)n);
    RdVal v; v.tag = RD_STRUCT; v.as.st = st; return v;
}

void rd_struct_set(RdVal st, int64_t i, const char *name, RdVal v) {
    st.as.st->names[i] = name;
    st.as.st->fields[i] = v;
}

RdVal rd_struct_get(RdVal st, const char *name) {
    if (st.tag == RD_OK || st.tag == RD_STRUCT || st.tag == RD_ERR) {
        RdStruct *s = st.as.st;
        if (!s) rd_abort("missing struct");
        for (int64_t i = 0; i < s->len; i++) {
            if (strcmp(s->names[i], name) == 0) return s->fields[i];
        }
        rd_abort("missing struct field");
    }
    rd_abort("field access needs a struct");
    return rd_void();
}

RdVal rd_enum_new(const char *name, int has_payload, RdVal payload) {
    RdVal st = rd_struct_new(name, has_payload ? 1 : 0);
    st.tag = RD_ENUM;
    if (has_payload) rd_struct_set(st, 0, "payload", payload);
    return st;
}

RdVal rd_str_len(RdVal s) { return rd_i64(rd_as_str(s).len); }

RdVal rd_str_split(RdVal s, RdVal sep) {
    RdStr a = rd_as_str(s);
    RdStr b = rd_as_str(sep);
    RdVal out = rd_list_new();
    if (b.len == 0) {
        rd_list_push(out, s);
        return out;
    }
    int64_t start = 0;
    for (int64_t i = 0; i + b.len <= a.len; ) {
        if (memcmp(a.ptr + i, b.ptr, (size_t)b.len) == 0) {
            rd_list_push(out, rd_str_lit(a.ptr + start, i - start));
            i += b.len;
            start = i;
        } else i++;
    }
    rd_list_push(out, rd_str_lit(a.ptr + start, a.len - start));
    return out;
}

RdVal rd_str_lines(RdVal s) {
    RdVal parts = rd_str_split(s, rd_str_lit("\n", 1));
    if (parts.as.list->len > 0) {
        RdVal last = parts.as.list->data[parts.as.list->len - 1];
        if (last.tag == RD_STR && last.as.s.len == 0) parts.as.list->len--;
    }
    return parts;
}

RdVal rd_str_trim(RdVal s) {
    RdStr a = rd_as_str(s);
    int64_t i = 0, j = a.len;
    while (i < j && isspace((unsigned char)a.ptr[i])) i++;
    while (j > i && isspace((unsigned char)a.ptr[j - 1])) j--;
    return rd_str_lit(a.ptr + i, j - i);
}

RdVal rd_str_contains(RdVal s, RdVal part) {
    RdStr a = rd_as_str(s), b = rd_as_str(part);
    if (b.len == 0) return rd_bool(1);
    for (int64_t i = 0; i + b.len <= a.len; i++) {
        if (memcmp(a.ptr + i, b.ptr, (size_t)b.len) == 0) return rd_bool(1);
    }
    return rd_bool(0);
}
RdVal rd_str_starts_with(RdVal s, RdVal part) {
    RdStr a = rd_as_str(s), b = rd_as_str(part);
    return rd_bool(a.len >= b.len && memcmp(a.ptr, b.ptr, (size_t)b.len) == 0);
}
RdVal rd_str_ends_with(RdVal s, RdVal part) {
    RdStr a = rd_as_str(s), b = rd_as_str(part);
    return rd_bool(a.len >= b.len && memcmp(a.ptr + a.len - b.len, b.ptr, (size_t)b.len) == 0);
}
RdVal rd_str_replace(RdVal s, RdVal oldv, RdVal newv) {
    RdVal parts = rd_str_split(s, oldv);
    RdVal out = rd_str_lit("", 0);
    for (int64_t i = 0; i < parts.as.list->len; i++) {
        if (i) out = rd_concat(out, newv);
        out = rd_concat(out, parts.as.list->data[i]);
    }
    return out;
}
RdVal rd_str_slice(RdVal s, RdVal start, RdVal end) {
    RdStr a = rd_as_str(s);
    int64_t i = rd_as_i64(start), j = rd_as_i64(end);
    if (i < 0 || j < i || j > a.len) rd_abort("string slice out of bounds");
    return rd_str_lit(a.ptr + i, j - i);
}
RdVal rd_str_lower(RdVal s) {
    RdStr a = rd_as_str(s);
    char *p = (char *)rd_alloc((size_t)a.len + 1);
    for (int64_t i = 0; i < a.len; i++) p[i] = (char)tolower((unsigned char)a.ptr[i]);
    p[a.len] = 0;
    RdVal v; v.tag = RD_STR; v.as.s.ptr = p; v.as.s.len = a.len; return v;
}
RdVal rd_str_upper(RdVal s) {
    RdStr a = rd_as_str(s);
    char *p = (char *)rd_alloc((size_t)a.len + 1);
    for (int64_t i = 0; i < a.len; i++) p[i] = (char)toupper((unsigned char)a.ptr[i]);
    p[a.len] = 0;
    RdVal v; v.tag = RD_STR; v.as.s.ptr = p; v.as.s.len = a.len; return v;
}

static RdVal parse_i64_str(RdStr a) {
    char *tmp = (char *)rd_alloc((size_t)a.len + 1);
    memcpy(tmp, a.ptr, (size_t)a.len);
    tmp[a.len] = 0;
    char *end = NULL;
    errno = 0;
    long long v = strtoll(tmp, &end, 10);
    if (errno || end == tmp || *end != 0) return rd_err(rd_error(rd_str_lit("invalid i64", 11)));
    return rd_ok(rd_i64((int64_t)v));
}
static RdVal parse_f64_str(RdStr a) {
    char *tmp = (char *)rd_alloc((size_t)a.len + 1);
    memcpy(tmp, a.ptr, (size_t)a.len);
    tmp[a.len] = 0;
    char *end = NULL;
    errno = 0;
    double v = strtod(tmp, &end);
    if (errno || end == tmp || *end != 0) return rd_err(rd_error(rd_str_lit("invalid f64", 11)));
    return rd_ok(rd_f64(v));
}

RdVal rd_str_to_i64(RdVal s) { return parse_i64_str(rd_as_str(s)); }
RdVal rd_str_to_f64(RdVal s) { return parse_f64_str(rd_as_str(s)); }
RdVal rd_i64_parse(RdVal s) { return parse_i64_str(rd_as_str(s)); }
RdVal rd_f64_parse(RdVal s) { return parse_f64_str(rd_as_str(s)); }
RdVal rd_i64_from_f64(RdVal v) {
    if (v.tag != RD_F64) rd_abort("from_f64 needs f64");
    return rd_i64((int64_t)v.as.f);
}
RdVal rd_f64_from_i64(RdVal v) { return rd_f64((double)rd_as_i64(v)); }

int rd_main_status(RdVal v) {
    if (v.tag == RD_ERR) {
        RdVal msg = rd_struct_get(v, "msg");
        fprintf(stderr, "error: %.*s\n", (int)msg.as.s.len, msg.as.s.ptr);
        return 1;
    }
    return 0;
}

static RdVal unimplemented(const char *name) {
    char buf[128];
    snprintf(buf, sizeof buf, "%s is not implemented yet", name);
    rd_abort(buf);
    return rd_void();
}

RdVal rd_fs_read(RdVal path) { (void)path; return unimplemented("fs.read"); }
RdVal rd_fs_write(RdVal path, RdVal contents) { (void)path; (void)contents; return unimplemented("fs.write"); }
RdVal rd_fs_append(RdVal path, RdVal contents) { (void)path; (void)contents; return unimplemented("fs.append"); }
RdVal rd_fs_exists(RdVal path) { (void)path; return unimplemented("fs.exists"); }
RdVal rd_fs_remove(RdVal path) { (void)path; return unimplemented("fs.remove"); }
RdVal rd_fs_mkdir(RdVal path) { (void)path; return unimplemented("fs.mkdir"); }
RdVal rd_fs_walk(RdVal path) { (void)path; return unimplemented("fs.walk"); }
RdVal rd_env_args(void) {
    RdVal out = rd_list_new();
    for (int i = 1; i < g_argc; i++) {
        rd_list_push(out, rd_str_lit(g_argv[i], (int64_t)strlen(g_argv[i])));
    }
    return out;
}
RdVal rd_env_get(RdVal name) { (void)name; return unimplemented("env.get"); }
RdVal rd_env_get_or(RdVal name, RdVal def) { (void)name; return def; }
RdVal rd_env_cwd(void) { return unimplemented("env.cwd"); }
RdVal rd_proc_run(RdVal args) { (void)args; return unimplemented("proc.run"); }
RdVal rd_time_sleep(RdVal d) { (void)d; return unimplemented("time.sleep"); }
RdVal rd_time_now_ms(void) { return unimplemented("time.now_ms"); }
RdVal rd_time_duration_ms(RdVal d) {
    return rd_i64(rd_as_i64(d));
}
RdVal rd_http_get(RdVal url) { (void)url; return unimplemented("http.get"); }
RdVal rd_http_get_timeout(RdVal url, RdVal timeout) { (void)url; (void)timeout; return unimplemented("http.get_timeout"); }
RdVal rd_http_post(RdVal url, RdVal body) { (void)url; (void)body; return unimplemented("http.post"); }
RdVal rd_http_post_timeout(RdVal url, RdVal body, RdVal timeout) { (void)url; (void)body; (void)timeout; return unimplemented("http.post_timeout"); }
RdVal rd_json_parse_unsupported(void) { return unimplemented("json.parse"); }
RdVal rd_json_stringify_unsupported(RdVal v) { (void)v; return unimplemented("json.stringify"); }
