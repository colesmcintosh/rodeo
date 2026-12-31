#ifndef RODEO_RT_H
#define RODEO_RT_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *ptr;
    int64_t len;
    int64_t cap;
} RdStr;

typedef struct RdList RdList;
typedef struct RdMap RdMap;
typedef struct RdStruct RdStruct;

typedef enum {
    RD_VOID = 0,
    RD_I64,
    RD_F64,
    RD_BOOL,
    RD_STR,
    RD_DUR,
    RD_LIST,
    RD_MAP,
    RD_STRUCT,
    RD_ENUM,
    RD_OK,
    RD_ERR,
    RD_NULL
} RdTag;

typedef struct RdVal {
    RdTag tag;
    union {
        int64_t i;
        double f;
        int b;
        RdStr s;
        RdList *list;
        RdMap *map;
        RdStruct *st;
        struct RdVal *ok; /* RD_OK owns one arena-allocated payload. */
    } as;
} RdVal;

struct RdList {
    RdVal *data;
    int64_t *idata;
    RdStr *sdata;
    int64_t len;
    int64_t cap;
    int elem; /* 0 = boxed RdVal, 1 = unboxed i64, 2 = unboxed str */
};

RdVal rd_list_new_i64(void);
RdVal rd_list_push_i64(RdVal list, int64_t item);
int64_t rd_list_get_i64(RdVal list, int64_t index);
RdStr rd_list_get_str(RdVal list, int64_t index);

typedef struct {
    RdStr key_s;
    int64_t key_i;
    uint64_t hash;
    int key_is_str;
    RdVal value;
} RdMapEntry;

struct RdMap {
    RdMapEntry *data;
    int64_t len;
    int64_t cap;
    int64_t *buckets;
    int64_t nbuckets;
};

struct RdStruct {
    const char *type_name;
    const char **names;
    RdVal *fields;
    int64_t len;
};

void rd_init(int argc, char **argv);
void *rd_alloc(size_t n);
void rd_abort(const char *msg);

RdVal rd_i64(int64_t v);
RdVal rd_f64(double v);
RdVal rd_bool(int v);
RdVal rd_dur(int64_t ms);
RdVal rd_str_lit(const char *s, int64_t len);

static inline RdVal rd_void(void) {
    RdVal v;
    v.tag = RD_VOID;
    v.as.i = 0;
    return v;
}

/* Generated C literals live for the entire program and are NUL-terminated.
 * This flag marks immutable storage, never writable string capacity. */
#define RD_STR_STATIC (1LL << 61)
static inline RdVal rd_str_static(const char *s, int64_t len) {
    RdVal v;
    v.tag = RD_STR;
    v.as.s = (RdStr){s, len, RD_STR_STATIC};
    return v;
}
RdVal rd_ok(RdVal v);
static inline RdVal rd_ok_value(RdVal v) {
    if (v.tag != RD_OK || !v.as.ok) rd_abort("expected Ok");
    return *v.as.ok;
}
RdVal rd_err(RdVal err);
RdVal rd_error(RdVal msg);

int64_t rd_as_i64(RdVal v);

static inline RdStr rd_as_str(RdVal v) {
    if (v.tag != RD_STR) rd_abort("expected str");
    return v.as.s;
}

/* String-list helpers used by split/lines. Kept inline so CSV-style scans
 * do not pay an out-of-line call for every field. */
static inline RdVal rd_list_new_str(void) {
    RdList *l = (RdList *)rd_alloc(sizeof(RdList));
    l->data = NULL;
    l->idata = NULL;
    l->sdata = NULL;
    l->len = 0;
    l->cap = 0;
    l->elem = 2;
    RdVal v;
    v.tag = RD_LIST;
    v.as.list = l;
    return v;
}

int rd_truthy_err(RdVal v);

RdVal rd_print(RdVal v);
RdVal rd_str_of(RdVal v);
RdVal rd_concat(RdVal a, RdVal b);
RdVal rd_str_append(RdVal a, RdVal b);
RdVal rd_str_append_bytes(RdVal a, const char *bytes, int64_t len);
RdVal rd_str_append_i64(RdVal a, int64_t n);
RdVal rd_add(RdVal a, RdVal b);
RdVal rd_sub(RdVal a, RdVal b);
RdVal rd_mul(RdVal a, RdVal b);
RdVal rd_div(RdVal a, RdVal b);
RdVal rd_rem(RdVal a, RdVal b);
RdVal rd_neg(RdVal a);
RdVal rd_not(RdVal a);
RdVal rd_eq(RdVal a, RdVal b);
RdVal rd_ne(RdVal a, RdVal b);
RdVal rd_lt(RdVal a, RdVal b);
RdVal rd_le(RdVal a, RdVal b);
RdVal rd_gt(RdVal a, RdVal b);
RdVal rd_ge(RdVal a, RdVal b);
RdVal rd_and(RdVal a, RdVal b);
RdVal rd_or(RdVal a, RdVal b);

RdVal rd_list_new(void);
RdVal rd_list_push(RdVal list, RdVal item);

static inline RdVal rd_list_push_str(RdVal list, RdStr item) {
    if (list.tag != RD_LIST) rd_abort("push needs a list");
    RdList *l = list.as.list;
    if (l->elem != 2) {
        RdVal v;
        v.tag = RD_STR;
        v.as.s = item;
        return rd_list_push(list, v);
    }
    if (l->len == l->cap) {
        int64_t cap = l->cap ? l->cap * 2 : 4;
        RdStr *data = (RdStr *)rd_alloc(sizeof(RdStr) * (size_t)cap);
        if (l->len) memcpy(data, l->sdata, sizeof(RdStr) * (size_t)l->len);
        l->sdata = data;
        l->cap = cap;
    }
    l->sdata[l->len++] = item;
    return rd_void();
}
RdVal rd_list_sort(RdVal list);
typedef RdVal (*RdFn1)(RdVal);
RdVal rd_list_sort_by(RdVal list, RdFn1 key);
RdVal rd_list_sort_by_cached(RdVal list, RdFn1 key);
RdVal rd_str_join(RdVal list, RdVal sep);
RdVal rd_num_fmt(RdVal n, RdVal decimals);
RdVal rd_list_len(RdVal list);
RdVal rd_list_get(RdVal list, RdVal index);
void rd_list_set(RdVal list, RdVal index, RdVal item);
RdVal rd_list_get_ok(RdVal list, RdVal index);
RdVal rd_list_slice(RdVal list, RdVal start, RdVal end);
RdVal rd_list_contains(RdVal list, RdVal item);

RdVal rd_map_new(void);
RdVal rd_map_set(RdVal map, RdVal key, RdVal value);
RdVal rd_map_update(RdVal map, RdVal key, RdVal def, RdVal rhs, RdVal (*op)(RdVal, RdVal));
RdVal rd_map_get(RdVal map, RdVal key);
RdVal rd_map_get_or(RdVal map, RdVal key, RdVal def);
RdVal rd_map_has(RdVal map, RdVal key);
RdVal rd_map_keys(RdVal map);
RdVal rd_map_len(RdVal map);

RdVal rd_struct_new(const char *type_name, int64_t n);
void rd_struct_set(RdVal st, int64_t i, const char *name, RdVal v);
RdVal rd_struct_get(RdVal st, const char *name);

RdVal rd_enum_new(const char *name, int has_payload, RdVal payload);
RdVal rd_enum_fields(const char *name, int n, const char **fields, RdVal *vals);

RdVal rd_str_len(RdVal s);
RdVal rd_str_lines(RdVal s);

/* Split a string into borrowed field views. A one-byte separator uses memchr
 * so CSV-style scans do not call memcmp at every byte. */
static inline RdVal rd_split_into(RdVal s, RdVal sep, RdVal out) {
    RdStr a = rd_as_str(s);
    RdStr b = rd_as_str(sep);
    if (b.len == 0) {
        rd_list_push_str(out, a);
        return out;
    }
    int64_t start = 0;
    if (b.len == 1) {
        int64_t i = 0;
        while (i < a.len) {
            const char *hit = (const char *)memchr(
                a.ptr + i, (unsigned char)b.ptr[0], (size_t)(a.len - i));
            if (!hit) break;
            int64_t at = (int64_t)(hit - a.ptr);
            RdStr part = {a.ptr + start, at - start, 0};
            rd_list_push_str(out, part);
            i = at + 1;
            start = i;
        }
    } else {
        for (int64_t i = 0; i + b.len <= a.len;) {
            if (memcmp(a.ptr + i, b.ptr, (size_t)b.len) == 0) {
                RdStr part = {a.ptr + start, i - start, 0};
                rd_list_push_str(out, part);
                i += b.len;
                start = i;
            } else {
                i++;
            }
        }
    }
    RdStr tail = {a.ptr + start, a.len - start, 0};
    rd_list_push_str(out, tail);
    return out;
}

static inline RdVal rd_str_split(RdVal s, RdVal sep) {
    return rd_split_into(s, sep, rd_list_new_str());
}

/* For indexed, non-escaping splits. The caller owns the initial list storage. */
typedef struct {
    RdList list;
    RdStr fields[4];
} RdLocalSplit;

static inline RdVal rd_str_split_local(RdVal s, RdVal sep, RdLocalSplit *storage) {
    /* rd_list_push_str spills larger lists into the arena as usual. */
    storage->list = (RdList){
        .sdata = storage->fields,
        .cap = sizeof storage->fields / sizeof storage->fields[0],
        .elem = 2
    };
    return rd_split_into(s, sep, (RdVal){.tag = RD_LIST, .as.list = &storage->list});
}
RdVal rd_str_trim(RdVal s);
RdVal rd_str_contains(RdVal s, RdVal part);
RdVal rd_str_starts_with(RdVal s, RdVal part);
RdVal rd_str_ends_with(RdVal s, RdVal part);
RdVal rd_str_replace(RdVal s, RdVal oldv, RdVal newv);
RdVal rd_str_slice(RdVal s, RdVal start, RdVal end);
RdVal rd_str_lower(RdVal s);
RdVal rd_str_upper(RdVal s);
RdVal rd_str_to_i64(RdVal s);
RdVal rd_str_to_f64(RdVal s);

RdVal rd_i64_parse(RdVal s);
RdVal rd_f64_parse(RdVal s);
RdVal rd_i64_from_f64(RdVal v);
RdVal rd_f64_from_i64(RdVal v);

int rd_main_status(RdVal v);

/* stdlib filled in later PRs; stubs abort with a clear message until then */
RdVal rd_fs_read(RdVal path);
RdVal rd_fs_write(RdVal path, RdVal contents);
RdVal rd_fs_append(RdVal path, RdVal contents);
RdVal rd_fs_exists(RdVal path);
RdVal rd_fs_remove(RdVal path);
RdVal rd_fs_mkdir(RdVal path);
RdVal rd_fs_walk(RdVal path);
RdVal rd_env_args(void);
RdVal rd_env_get(RdVal name);
RdVal rd_env_get_or(RdVal name, RdVal def);
RdVal rd_env_cwd(void);
RdVal rd_proc_run(RdVal args);
RdVal rd_time_sleep(RdVal d);
RdVal rd_time_now_ms(void);
RdVal rd_time_duration_ms(RdVal d);
RdVal rd_http_get(RdVal url);
RdVal rd_http_get_timeout(RdVal url, RdVal timeout);
RdVal rd_http_post(RdVal url, RdVal body);
RdVal rd_http_post_timeout(RdVal url, RdVal body, RdVal timeout);
typedef struct {
    const char *p;
    const char *err;
    char *err_buf;
    char path[256];
    int path_len;
    int path_mark[32];
    int path_depth;
    int depth;
} RdJson;

void rd_json_init(RdJson *j, RdVal s);
RdVal rd_json_finish(RdJson *j, RdVal v);
void rd_json_ws(RdJson *j);
int rd_json_take(RdJson *j, char c);
RdVal rd_json_read_str(RdJson *j);
RdVal rd_json_read_i64(RdJson *j);
RdVal rd_json_read_f64(RdJson *j);
RdVal rd_json_read_bool(RdJson *j);
void rd_json_skip_value(RdJson *j);
int rd_json_read_key(RdJson *j, const char **name, int64_t *len);
RdVal rd_json_read_desc(RdJson *j, const char *desc);
void rd_json_path_field(RdJson *j, const char *name, int64_t len);
void rd_json_path_index(RdJson *j, int64_t index);
void rd_json_path_pop(RdJson *j);
void rd_json_fail(RdJson *j, const char *expected);
void rd_json_fail_got(RdJson *j, const char *expected, const char *got);
void rd_json_fail_missing(RdJson *j, const char *field, int64_t len);
RdVal rd_json_parse(RdVal s, const char *desc);
RdVal rd_json_stringify(RdVal v);

void rd_repl_write_snapshot(const char *path, int n, const char **names, RdVal *vals);
void rd_repl_write_display(const char *path, RdVal v);

RdVal rd_task_spawn(RdFn1 fn, RdVal arg);
RdVal rd_task_join(RdVal handle);
RdVal rd_task_map(RdVal list, RdFn1 fn, RdVal workers);

#endif
