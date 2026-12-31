#define _DARWIN_C_SOURCE
#define _GNU_SOURCE
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "rodeo_rt.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdint.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <pthread.h>
#include <time.h>
#include <signal.h>
#include <sys/resource.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/syscall.h>
#endif
#if defined(__APPLE__)
#include <spawn.h>
#ifndef POSIX_SPAWN_CLOEXEC_DEFAULT
#define POSIX_SPAWN_CLOEXEC_DEFAULT 0x4000
#endif
extern char **environ;
#endif
#ifdef RD_WITH_CURL
#include <curl/curl.h>
#endif

#ifndef RD_VERSION
#define RD_VERSION "0.1.0"
#endif
#define RD_USER_AGENT "rodeo/" RD_VERSION

typedef struct ArenaBlock {
    struct ArenaBlock *next;
    size_t cap;
    size_t len;
} ArenaBlock;

static __thread ArenaBlock *arena_head = NULL;
static __thread void *arena_last = NULL;
static __thread size_t arena_last_n = 0;
static int g_argc = 0;
static char **g_argv = NULL;

static ArenaBlock *arena_new_block(size_t need) {
    size_t cap = 1024 * 1024;
    while (cap < need) {
        if (cap > SIZE_MAX / 2) {
            cap = need;
            break;
        }
        cap *= 2;
    }
    ArenaBlock *block = (ArenaBlock *)malloc(sizeof(ArenaBlock) + cap);
    if (!block) {
        fprintf(stderr, "error: out of memory\n");
        exit(1);
    }
    block->next = NULL;
    block->cap = cap;
    block->len = 0;
    return block;
}

static char crash_stack[64 * 1024];
static uintptr_t stack_lo = 0;
static uintptr_t stack_hi = 0;

static int fault_is_stack_overflow(void *addr) {
    uintptr_t fault = (uintptr_t)addr;
    if (stack_hi <= stack_lo) return 0;
    if (fault >= stack_lo && fault < stack_hi) return 1;
    if (fault + 8192 >= stack_lo && fault < stack_lo) return 1;
    return 0;
}

static void rd_crash(int sig, siginfo_t *info, void *ctx) {
    (void)ctx;
    const char *msg = "error: runtime crash\n";
    if (sig == SIGSEGV) {
        if (info && fault_is_stack_overflow(info->si_addr)) {
            msg = "error: stack overflow (recursion too deep)\n";
        } else {
            msg = "error: runtime crash (segmentation fault)\n";
        }
    } else if (sig == SIGFPE) msg = "error: runtime crash (arithmetic fault)\n";
    else if (sig == SIGABRT) msg = "error: runtime crash (aborted)\n";
    write(2, msg, strlen(msg));
    _exit(1);
}

void rd_init(int argc, char **argv) {
    g_argc = argc;
    g_argv = argv;
    struct rlimit lim;
    if (getrlimit(RLIMIT_STACK, &lim) == 0) {
        rlim_t want = 64 * 1024 * 1024;
        if (lim.rlim_cur < want) {
            lim.rlim_cur = want;
            if (lim.rlim_max != RLIM_INFINITY && lim.rlim_cur > lim.rlim_max) lim.rlim_cur = lim.rlim_max;
            setrlimit(RLIMIT_STACK, &lim);
        }
    }
#ifdef __APPLE__
    {
        pthread_t self = pthread_self();
        void *hi = pthread_get_stackaddr_np(self);
        size_t size = pthread_get_stacksize_np(self);
        stack_hi = (uintptr_t)hi;
        stack_lo = stack_hi - size;
    }
#else
    pthread_attr_t attr;
    if (pthread_getattr_np(pthread_self(), &attr) == 0) {
        void *addr = NULL;
        size_t size = 0;
        if (pthread_attr_getstack(&attr, &addr, &size) == 0) {
            stack_lo = (uintptr_t)addr;
            stack_hi = stack_lo + size;
        }
        pthread_attr_destroy(&attr);
    }
#endif
    stack_t ss;
    ss.ss_sp = crash_stack;
    ss.ss_size = sizeof crash_stack;
    ss.ss_flags = 0;
    sigaltstack(&ss, NULL);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = rd_crash;
    sa.sa_flags = SA_ONSTACK | SA_SIGINFO;
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGFPE, &sa, NULL);
    sigaction(SIGABRT, &sa, NULL);
    arena_head = arena_new_block(1024 * 1024);
}

static void *rd_alloc_unlocked(size_t n) {
    n = (n + 7u) & ~7u;
    if (!arena_head) arena_head = arena_new_block(n);
    if (arena_head->len + n > arena_head->cap) {
        ArenaBlock *block = arena_new_block(n);
        block->next = arena_head;
        arena_head = block;
    }
    void *p = (char *)(arena_head + 1) + arena_head->len;
    arena_head->len += n;
    arena_last = p;
    arena_last_n = n;
    return p;
}

void *rd_alloc(size_t n) {
    return rd_alloc_unlocked(n);
}

static int arena_grow_last(void *p, size_t old_n, size_t new_n) {
    new_n = (new_n + 7u) & ~7u;
    if (p != arena_last || old_n != arena_last_n) return 0;
    if (!arena_head) return 0;
    char *base = (char *)(arena_head + 1);
    if ((char *)p + old_n != base + arena_head->len) return 0;
    if (arena_head->len - old_n + new_n > arena_head->cap) return 0;
    arena_head->len = arena_head->len - old_n + new_n;
    arena_last_n = new_n;
    return 1;
}

#define RD_STR_MALLOC (1LL << 62)

static int64_t str_cap(RdStr s) { return s.cap & ~(RD_STR_MALLOC | RD_STR_STATIC); }
static int str_is_malloc(RdStr s) { return (s.cap & RD_STR_MALLOC) != 0; }

static RdVal str_view(const char *p, int64_t len) {
    RdVal v;
    v.tag = RD_STR;
    v.as.s.ptr = p;
    v.as.s.len = len;
    v.as.s.cap = 0;
    return v;
}

static const char *rd_cstr(RdStr s) {
    if (s.len == 0) return "";
    if (s.ptr && memchr(s.ptr, 0, (size_t)s.len)) {
        rd_abort("string contains an interior NUL");
    }
    if ((s.cap & RD_STR_STATIC) || (str_cap(s) > s.len && s.ptr[s.len] == 0)) return s.ptr;
    char *p = (char *)rd_alloc((size_t)s.len + 1);
    memcpy(p, s.ptr, (size_t)s.len);
    p[s.len] = 0;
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
    RdStr out = {p, len, (int64_t)((len + 1 + 7) & ~7)};
    return out;
}

RdVal rd_i64(int64_t x) { RdVal v; v.tag = RD_I64; v.as.i = x; return v; }
RdVal rd_f64(double x) { RdVal v; v.tag = RD_F64; v.as.f = x; return v; }
RdVal rd_bool(int x) { RdVal v; v.tag = RD_BOOL; v.as.b = x ? 1 : 0; return v; }
RdVal rd_dur(int64_t ms) { RdVal v; v.tag = RD_DUR; v.as.i = ms; return v; }
RdVal rd_str_lit(const char *s, int64_t len) {
    RdVal v; v.tag = RD_STR; v.as.s = str_copy(s, len); return v;
}

RdVal rd_ok(RdVal inner) {
    RdVal v; v.tag = RD_OK;
    v.as.ok = (RdVal *)rd_alloc(sizeof(RdVal));
    *v.as.ok = inner;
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

/* Concatenated length plus the trailing NUL. Overflow would wrap the
 * allocation size and then copy the original operand lengths. */
static int64_t str_concat_need(int64_t xlen, int64_t ylen) {
    int64_t total = 0;
    int64_t need = 0;
    if (xlen < 0 || ylen < 0) rd_abort("integer overflow");
    if (__builtin_add_overflow(xlen, ylen, &total)) rd_abort("integer overflow");
    if (__builtin_add_overflow(total, (int64_t)1, &need)) rd_abort("integer overflow");
    if ((uint64_t)need > (uint64_t)SIZE_MAX) rd_abort("integer overflow");
    return need;
}

static int64_t str_grown_cap(int64_t cap, int64_t need) {
    int64_t grown = cap > 0 ? cap : 16;
    if (cap > 0 && __builtin_mul_overflow(cap, (int64_t)2, &grown)) {
        grown = need;
    }
    while (grown < need) {
        if (__builtin_mul_overflow(grown, (int64_t)2, &grown)) {
            grown = need;
            break;
        }
    }
    if (grown < need || (uint64_t)grown > (uint64_t)SIZE_MAX) {
        rd_abort("integer overflow");
    }
    return grown;
}

RdVal rd_concat(RdVal a, RdVal b) {
    RdStr x = rd_as_str(rd_str_of(a));
    RdStr y = rd_as_str(rd_str_of(b));
    int64_t need = str_concat_need(x.len, y.len);
    int64_t total = need - 1;
    int64_t cap = need < 16 ? 16 : need;
    char *p = (char *)rd_alloc((size_t)cap);
    if (x.len > 0) memcpy(p, x.ptr, (size_t)x.len);
    if (y.len > 0) memcpy(p + x.len, y.ptr, (size_t)y.len);
    p[total] = 0;
    RdVal v; v.tag = RD_STR; v.as.s.ptr = p; v.as.s.len = total; v.as.s.cap = cap;
    return v;
}

RdVal rd_str_append(RdVal a, RdVal b) {
    if (a.tag != RD_STR) return rd_add(a, b);
    RdStr x = rd_as_str(rd_str_of(a));
    RdStr y = rd_as_str(rd_str_of(b));
    int64_t need = str_concat_need(x.len, y.len);
    int64_t total = need - 1;
    char ytmp[256];
    const char *ysrc = y.ptr;
    if (y.len > 0 && y.len < (int64_t)sizeof ytmp) {
        memcpy(ytmp, y.ptr, (size_t)y.len);
        ysrc = ytmp;
    }
    char *p = (char *)x.ptr;
    int64_t cap = str_cap(x);
    int owned = str_is_malloc(x);
    if (!p || cap < need) {
        int64_t grown = str_grown_cap(cap, need);
        if (owned && p) {
            char *nbuf = (char *)realloc(p, (size_t)grown);
            if (!nbuf) rd_abort("out of memory");
            p = nbuf;
        } else {
            char *nbuf = (char *)malloc((size_t)grown);
            if (!nbuf) rd_abort("out of memory");
            if (x.len > 0) memcpy(nbuf, x.ptr, (size_t)x.len);
            p = nbuf;
        }
        cap = grown;
        owned = 1;
    }
    if (y.len > 0) memcpy(p + x.len, ysrc, (size_t)y.len);
    p[total] = 0;
    RdVal v; v.tag = RD_STR; v.as.s.ptr = p; v.as.s.len = total;
    v.as.s.cap = owned ? (cap | RD_STR_MALLOC) : cap;
    return v;
}

RdVal rd_str_append_bytes(RdVal a, const char *bytes, int64_t len) {
    RdVal piece;
    piece.tag = RD_STR;
    piece.as.s.ptr = bytes;
    piece.as.s.len = len;
    piece.as.s.cap = 0;
    return rd_str_append(a, piece);
}

RdVal rd_str_append_i64(RdVal a, int64_t n) {
    char buf[32];
    int len = snprintf(buf, sizeof buf, "%lld", (long long)n);
    return rd_str_append_bytes(a, buf, len);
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
static void check_i64_division(int64_t a, int64_t b) {
    if (b == 0) rd_abort("division by zero");
    /* C requires a representable quotient for both / and %. */
    if (a == INT64_MIN && b == -1) rd_abort("integer overflow");
}
RdVal rd_div(RdVal a, RdVal b) {
    need_num(a, b);
    if (a.tag == RD_I64) {
        check_i64_division(a.as.i, b.as.i);
        return rd_i64(a.as.i / b.as.i);
    }
    if (b.as.f == 0.0) rd_abort("division by zero");
    return rd_f64(a.as.f / b.as.f);
}
RdVal rd_rem(RdVal a, RdVal b) {
    if (a.tag != RD_I64 || b.tag != RD_I64) rd_abort("% needs i64 operands");
    check_i64_division(a.as.i, b.as.i);
    return rd_i64(a.as.i % b.as.i);
}
RdVal rd_neg(RdVal a) {
    if (a.tag == RD_I64) {
        if (a.as.i == INT64_MIN) rd_abort("integer overflow");
        return rd_i64(-a.as.i);
    }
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

static void list_ensure_boxed(RdList *l) {
    if (!l || l->elem == 0) return;
    RdVal *data = NULL;
    if (l->cap > 0) {
        data = (RdVal *)rd_alloc(sizeof(RdVal) * (size_t)l->cap);
        for (int64_t i = 0; i < l->len; i++) {
            if (l->elem == 1) data[i] = rd_i64(l->idata[i]);
            else {
                RdVal v; v.tag = RD_STR; v.as.s = l->sdata[i];
                data[i] = v;
            }
        }
    }
    l->data = data;
    l->idata = NULL;
    l->sdata = NULL;
    l->elem = 0;
}

RdVal rd_list_new(void) {
    RdList *l = (RdList *)rd_alloc(sizeof(RdList));
    l->data = NULL;
    l->idata = NULL;
    l->sdata = NULL;
    l->len = 0;
    l->cap = 0;
    l->elem = 0;
    RdVal v; v.tag = RD_LIST; v.as.list = l; return v;
}

RdVal rd_list_new_i64(void) {
    RdList *l = (RdList *)rd_alloc(sizeof(RdList));
    l->data = NULL;
    l->idata = NULL;
    l->sdata = NULL;
    l->len = 0;
    l->cap = 0;
    l->elem = 1;
    RdVal v; v.tag = RD_LIST; v.as.list = l; return v;
}

RdVal rd_list_push_i64(RdVal list, int64_t item) {
    if (list.tag != RD_LIST) rd_abort("push needs a list");
    RdList *l = list.as.list;
    if (l->elem != 1) {
        return rd_list_push(list, rd_i64(item));
    }
    if (l->len == l->cap) {
        int64_t cap = l->cap ? l->cap * 2 : 4;
        int64_t *data = (int64_t *)rd_alloc(sizeof(int64_t) * (size_t)cap);
        if (l->len) memcpy(data, l->idata, sizeof(int64_t) * (size_t)l->len);
        l->idata = data;
        l->cap = cap;
    }
    l->idata[l->len++] = item;
    return rd_void();
}

RdStr rd_list_get_str(RdVal list, int64_t index) {
    if (list.tag != RD_LIST) rd_abort("index needs a list");
    RdList *l = list.as.list;
    if (index < 0 || index >= l->len) rd_abort("list index out of bounds");
    if (l->elem == 2) return l->sdata[index];
    list_ensure_boxed(l);
    if (l->data[index].tag != RD_STR) rd_abort("expected str");
    return l->data[index].as.s;
}

int64_t rd_list_get_i64(RdVal list, int64_t index) {
    if (list.tag != RD_LIST) rd_abort("index needs a list");
    RdList *l = list.as.list;
    if (index < 0 || index >= l->len) rd_abort("list index out of bounds");
    if (l->elem == 1) return l->idata[index];
    if (l->data[index].tag != RD_I64) rd_abort("expected i64");
    return l->data[index].as.i;
}

RdVal rd_list_push(RdVal list, RdVal item) {
    if (list.tag != RD_LIST) rd_abort("push needs a list");
    RdList *l = list.as.list;
    if (l->elem == 1 && item.tag == RD_I64) return rd_list_push_i64(list, item.as.i);
    if (l->elem == 2 && item.tag == RD_STR) return rd_list_push_str(list, item.as.s);
    list_ensure_boxed(l);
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

/* A split list stores RdStr directly. Compare its borrowed byte ranges
 * with the same ordering as boxed strings, including embedded NULs. */
static int str_cmp(const void *a, const void *b) {
    const RdStr *x = a, *y = b;
    int64_t n = x->len < y->len ? x->len : y->len;
    int c = n ? memcmp(x->ptr, y->ptr, (size_t)n) : 0;
    if (c) return c;
    return x->len < y->len ? -1 : x->len > y->len;
}

static int rd_val_cmp(RdVal a, RdVal b) {
    if (a.tag == RD_I64 && b.tag == RD_I64) return a.as.i < b.as.i ? -1 : a.as.i > b.as.i;
    if (a.tag == RD_F64 && b.tag == RD_F64) return a.as.f < b.as.f ? -1 : a.as.f > b.as.f;
    if (a.tag == RD_BOOL && b.tag == RD_BOOL) return a.as.b < b.as.b ? -1 : a.as.b > b.as.b;
    if (a.tag == RD_DUR && b.tag == RD_DUR) return a.as.i < b.as.i ? -1 : a.as.i > b.as.i;
    if (a.tag == RD_STR && b.tag == RD_STR) return str_cmp(&a.as.s, &b.as.s);
    rd_abort("sort needs orderable values");
    return 0;
}

static int rd_qsort_cmp(const void *a, const void *b) {
    return rd_val_cmp(*(const RdVal *)a, *(const RdVal *)b);
}

static int i64_cmp(const void *a, const void *b) {
    int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
    return x < y ? -1 : x > y;
}

RdVal rd_list_sort(RdVal list) {
    if (list.tag != RD_LIST) rd_abort("sort needs a list");
    RdList *l = list.as.list;
    if (l->len < 2) return rd_void();
    if (l->elem == 1) qsort(l->idata, (size_t)l->len, sizeof *l->idata, i64_cmp);
    else if (l->elem == 2) qsort(l->sdata, (size_t)l->len, sizeof *l->sdata, str_cmp);
    else qsort(l->data, (size_t)l->len, sizeof *l->data, rd_qsort_cmp);
    return rd_void();
}

RdVal rd_list_sort_by(RdVal list, RdFn1 key) {
    if (list.tag != RD_LIST) rd_abort("sort_by needs a list");
    if (!key) rd_abort("sort_by needs a named function");
    RdList *l = list.as.list;
    list_ensure_boxed(l);
    for (int64_t i = 1; i < l->len; i++) {
        RdVal item = l->data[i];
        RdVal k = key(item);
        int64_t j = i;
        while (j > 0 && rd_val_cmp(key(l->data[j - 1]), k) > 0) {
            l->data[j] = l->data[j - 1];
            j--;
        }
        l->data[j] = item;
    }
    return rd_void();
}

typedef struct {
    RdVal key;
    int64_t index;
} RdSortKey;

static int sort_key_cmp(const void *a, const void *b) {
    const RdSortKey *x = a, *y = b;
    int cmp = rd_val_cmp(x->key, y->key);
    /* Original position makes ties stable even with an unstable qsort. */
    return cmp ? cmp : (x->index > y->index) - (x->index < y->index);
}

/* Only for compiler-proven read-only keys with a total ordering. */
RdVal rd_list_sort_by_cached(RdVal list, RdFn1 key) {
    if (list.tag != RD_LIST || !key || list.as.list->len < 2)
        return rd_list_sort_by(list, key);
    RdList *l = list.as.list;
    list_ensure_boxed(l);
    int64_t n = l->len;
    /* Preserve insertion sort's first visits (1, 0, 2, ...) for diagnostics.
       Already ordered lists need no scratch space. */
    int64_t at = 1;
    RdVal right = key(l->data[1]);
    RdVal left = key(l->data[0]);
    while (rd_val_cmp(left, right) <= 0) {
        if (++at == n) return rd_void();
        left = right;
        right = key(l->data[at]);
    }

    if ((uint64_t)n > SIZE_MAX / sizeof(RdSortKey)) return rd_list_sort_by(list, key);
    RdSortKey *keys = malloc((size_t)n * sizeof(*keys));
    if (!keys) return rd_list_sort_by(list, key);
    for (int64_t i = 0; i < n; i++) {
        RdVal k = i == at ? right : i == at - 1 ? left : key(l->data[i]);
        keys[i] = (RdSortKey){k, i};
    }
    qsort(keys, (size_t)n, sizeof(*keys), sort_key_cmp);
    /* Reuse the key slots for the permutation. Keys may borrow input
       strings, so only the scratch array itself is ours to release. */
    for (int64_t i = 0; i < n; i++) keys[i].key = l->data[keys[i].index];
    for (int64_t i = 0; i < n; i++) l->data[i] = keys[i].key;
    free(keys);
    return rd_void();
}

RdVal rd_str_join(RdVal list, RdVal sep) {
    if (list.tag != RD_LIST) rd_abort("join needs a list");
    list_ensure_boxed(list.as.list);
    RdStr s = rd_as_str(sep);
    RdVal out = rd_str_static("", 0);
    for (int64_t i = 0; i < list.as.list->len; i++) {
        if (list.as.list->data[i].tag != RD_STR) rd_abort("join needs [str]");
        if (i && s.len > 0) out = rd_str_append_bytes(out, s.ptr, s.len);
        RdStr part = rd_as_str(list.as.list->data[i]);
        out = rd_str_append_bytes(out, part.ptr, part.len);
    }
    return out;
}

RdVal rd_num_fmt(RdVal n, RdVal decimals) {
    int64_t d = rd_as_i64(decimals);
    if (d < 0 || d > 20) rd_abort("fmt decimals must be between 0 and 20");
    double v = n.tag == RD_F64 ? n.as.f : (double)rd_as_i64(n);
    char buf[64];
    snprintf(buf, sizeof buf, "%.*f", (int)d, v);
    return rd_str_lit(buf, (int64_t)strlen(buf));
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
    if (list.as.list->elem == 1) return rd_i64(list.as.list->idata[i]);
    if (list.as.list->elem == 2) {
        RdVal v; v.tag = RD_STR; v.as.s = list.as.list->sdata[i];
        return v;
    }
    return list.as.list->data[i];
}

void rd_list_set(RdVal list, RdVal index, RdVal item) {
    if (list.tag != RD_LIST) rd_abort("index needs a list");
    RdList *l = list.as.list;
    int64_t i = rd_as_i64(index);
    if (i < 0 || i >= l->len) rd_abort("list index out of bounds");
    if (l->elem == 1 && item.tag == RD_I64) l->idata[i] = item.as.i;
    else if (l->elem == 2 && item.tag == RD_STR) l->sdata[i] = item.as.s;
    else {
        list_ensure_boxed(l);
        l->data[i] = item;
    }
}

RdVal rd_list_get_ok(RdVal list, RdVal index) {
    if (list.tag != RD_LIST) rd_abort("get needs a list");
    int64_t i = rd_as_i64(index);
    if (i < 0 || i >= list.as.list->len) return rd_err(rd_error(rd_str_lit("list index out of bounds", 24)));
    if (list.as.list->elem == 1) return rd_ok(rd_i64(list.as.list->idata[i]));
    if (list.as.list->elem == 2) {
        RdVal v; v.tag = RD_STR; v.as.s = list.as.list->sdata[i];
        return rd_ok(v);
    }
    return rd_ok(list.as.list->data[i]);
}

RdVal rd_list_slice(RdVal list, RdVal start, RdVal end) {
    if (list.tag == RD_STR) return rd_str_slice(list, start, end);
    if (list.tag != RD_LIST) rd_abort("slice needs a list");
    int64_t a = rd_as_i64(start), b = rd_as_i64(end);
    if (a < 0 || b < a || b > list.as.list->len) rd_abort("list slice out of bounds");
    RdVal out = list.as.list->elem == 1 ? rd_list_new_i64()
        : list.as.list->elem == 2 ? rd_list_new_str()
        : rd_list_new();
    for (int64_t i = a; i < b; i++) {
        if (list.as.list->elem == 1) rd_list_push_i64(out, list.as.list->idata[i]);
        else if (list.as.list->elem == 2) rd_list_push_str(out, list.as.list->sdata[i]);
        else rd_list_push(out, list.as.list->data[i]);
    }
    return out;
}

RdVal rd_list_contains(RdVal list, RdVal item) {
    if (list.tag == RD_STR) return rd_str_contains(list, item);
    if (list.tag != RD_LIST) rd_abort("contains needs a list");
    if (list.as.list->elem == 1 && item.tag == RD_I64) {
        for (int64_t i = 0; i < list.as.list->len; i++) {
            if (list.as.list->idata[i] == item.as.i) return rd_bool(1);
        }
        return rd_bool(0);
    }
    list_ensure_boxed(list.as.list);
    for (int64_t i = 0; i < list.as.list->len; i++) {
        if (val_eq(list.as.list->data[i], item)) return rd_bool(1);
    }
    return rd_bool(0);
}

RdVal rd_map_new(void) {
    RdMap *m = (RdMap *)rd_alloc(sizeof(RdMap));
    m->data = NULL;
    m->len = 0;
    m->cap = 0;
    m->buckets = NULL;
    m->nbuckets = 0;
    RdVal v; v.tag = RD_MAP; v.as.map = m; return v;
}

static int key_eq(RdMapEntry *e, RdVal key) {
    if (key.tag == RD_STR) return e->key_is_str && e->key_s.len == key.as.s.len && memcmp(e->key_s.ptr, key.as.s.ptr, (size_t)key.as.s.len) == 0;
    if (key.tag == RD_I64) return !e->key_is_str && e->key_i == key.as.i;
    return 0;
}

static uint64_t mix64(uint64_t x) {
    x ^= x >> 30;
    x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27;
    x *= 0x94d049bb133111ebULL;
    x ^= x >> 31;
    return x;
}

/* Word-at-a-time string hash. XOR-FNV of 8-byte chunks clusters keys such as
 * word0000/word0001 into long probe runs; splitmix after each load does not. */
static uint64_t map_hash(RdVal key) {
    if (key.tag != RD_STR) return mix64((uint64_t)key.as.i);
    const unsigned char *p = (const unsigned char *)key.as.s.ptr;
    int64_t n = key.as.s.len;
    uint64_t h = 0x9ae16a3b2f90404fULL ^ (uint64_t)n;
    while (n >= 8) {
        uint64_t w;
        memcpy(&w, p, 8);
        h = mix64(h ^ w);
        p += 8;
        n -= 8;
    }
    uint64_t tail = 0;
    if (n) memcpy(&tail, p, (size_t)n);
    return mix64(h ^ tail);
}

static void map_rehash(RdMap *m, int64_t nbuckets) {
    m->buckets = (int64_t *)rd_alloc(sizeof(int64_t) * (size_t)nbuckets);
    m->nbuckets = nbuckets;
    for (int64_t i = 0; i < nbuckets; i++) m->buckets[i] = -1;
    for (int64_t i = 0; i < m->len; i++) {
        uint64_t h = m->data[i].hash;
        int64_t slot = (int64_t)(h & (uint64_t)(nbuckets - 1));
        while (m->buckets[slot] >= 0) slot = (slot + 1) & (nbuckets - 1);
        m->buckets[slot] = i;
    }
}

static int64_t map_find(RdMap *m, RdVal key, uint64_t *hash_out) {
    uint64_t h = map_hash(key);
    *hash_out = h;
    if (!m->buckets || m->nbuckets == 0) return -1;
    int64_t slot = (int64_t)(h & (uint64_t)(m->nbuckets - 1));
    for (int64_t n = 0; n < m->nbuckets; n++) {
        int64_t i = m->buckets[slot];
        if (i < 0) return -1;
        if (m->data[i].hash == h && key_eq(&m->data[i], key)) return i;
        slot = (slot + 1) & (m->nbuckets - 1);
    }
    return -1;
}

static RdVal map_insert(RdMap *m, RdVal key, RdVal value, uint64_t h) {
    if (m->len == m->cap) {
        int64_t cap = m->cap ? m->cap * 2 : 4;
        RdMapEntry *data = (RdMapEntry *)rd_alloc(sizeof(RdMapEntry) * (size_t)cap);
        if (m->len) memcpy(data, m->data, sizeof(RdMapEntry) * (size_t)m->len);
        m->data = data;
        m->cap = cap;
    }
    if (m->nbuckets == 0 || (m->len + 1) * 10 >= m->nbuckets * 7) {
        int64_t nb = m->nbuckets ? m->nbuckets * 2 : 8;
        map_rehash(m, nb);
    }
    RdMapEntry *e = &m->data[m->len];
    if (key.tag == RD_STR) { e->key_is_str = 1; e->key_s = key.as.s; }
    else if (key.tag == RD_I64) { e->key_is_str = 0; e->key_i = key.as.i; }
    else rd_abort("map key must be str or i64");
    e->hash = h;
    e->value = value;
    int64_t slot = (int64_t)(h & (uint64_t)(m->nbuckets - 1));
    while (m->buckets[slot] >= 0) slot = (slot + 1) & (m->nbuckets - 1);
    m->buckets[slot] = m->len;
    m->len++;
    return rd_void();
}

RdVal rd_map_set(RdVal map, RdVal key, RdVal value) {
    if (map.tag != RD_MAP) rd_abort("set needs a map");
    RdMap *m = map.as.map;
    uint64_t h;
    int64_t i = map_find(m, key, &h);
    if (i >= 0) { m->data[i].value = value; return rd_void(); }
    return map_insert(m, key, value, h);
}

RdVal rd_map_update(RdVal map, RdVal key, RdVal def, RdVal rhs, RdVal (*op)(RdVal, RdVal)) {
    if (map.tag != RD_MAP) rd_abort("get_or needs a map");
    RdMap *m = map.as.map;
    uint64_t h;
    int64_t i = map_find(m, key, &h);
    /* Word-frequency counts hit this with +1. Skip the boxed op call. */
    if (op == rd_add && rhs.tag == RD_I64) {
        if (i < 0) {
            if (def.tag == RD_I64) {
                int64_t r;
                if (__builtin_add_overflow(def.as.i, rhs.as.i, &r)) rd_abort("integer overflow");
                return map_insert(m, key, rd_i64(r), h);
            }
        } else if (m->data[i].value.tag == RD_I64) {
            int64_t r;
            if (__builtin_add_overflow(m->data[i].value.as.i, rhs.as.i, &r)) {
                rd_abort("integer overflow");
            }
            m->data[i].value.as.i = r;
            return rd_void();
        }
    }
    if (i < 0) return map_insert(m, key, op(def, rhs), h);
    m->data[i].value = op(m->data[i].value, rhs);
    return rd_void();
}

static int64_t map_lookup(RdMap *m, RdVal key) {
    uint64_t h;
    return map_find(m, key, &h);
}

RdVal rd_map_get(RdVal map, RdVal key) {
    if (map.tag != RD_MAP) rd_abort("index needs a map");
    int64_t i = map_lookup(map.as.map, key);
    if (i < 0) rd_abort("missing map key");
    return map.as.map->data[i].value;
}

RdVal rd_map_get_or(RdVal map, RdVal key, RdVal def) {
    if (map.tag != RD_MAP) rd_abort("get_or needs a map");
    int64_t i = map_lookup(map.as.map, key);
    if (i < 0) return def;
    return map.as.map->data[i].value;
}

RdVal rd_map_has(RdVal map, RdVal key) {
    if (map.tag != RD_MAP) rd_abort("has needs a map");
    return rd_bool(map_lookup(map.as.map, key) >= 0);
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
    if (st.tag == RD_OK) {
        if (strcmp(name, "value") == 0) return rd_ok_value(st);
        rd_abort("missing struct field");
    }
    if (st.tag == RD_STRUCT || st.tag == RD_ERR) {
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

RdVal rd_enum_fields(const char *name, int n, const char **fields, RdVal *vals) {
    RdVal st = rd_struct_new(name, n);
    st.tag = RD_ENUM;
    for (int i = 0; i < n; i++) rd_struct_set(st, i, fields[i], vals[i]);
    return st;
}

RdVal rd_str_len(RdVal s) { return rd_i64(rd_as_str(s).len); }

RdVal rd_str_lines(RdVal s) {
    RdVal parts = rd_str_split(s, rd_str_lit("\n", 1));
    if (parts.as.list->len > 0) {
        RdStr last = rd_list_get_str(parts, parts.as.list->len - 1);
        if (last.len == 0) parts.as.list->len--;
    }
    return parts;
}

RdVal rd_str_trim(RdVal s) {
    RdStr a = rd_as_str(s);
    int64_t i = 0, j = a.len;
    while (i < j && isspace((unsigned char)a.ptr[i])) i++;
    while (j > i && isspace((unsigned char)a.ptr[j - 1])) j--;
    return str_view(a.ptr + i, j - i);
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
        if (i) out = rd_str_append(out, newv);
        out = rd_str_append(out, rd_list_get(parts, rd_i64(i)));
    }
    return out;
}
RdVal rd_str_slice(RdVal s, RdVal start, RdVal end) {
    RdStr a = rd_as_str(s);
    int64_t i = rd_as_i64(start), j = rd_as_i64(end);
    if (i < 0 || j < i || j > a.len) rd_abort("string slice out of bounds");
    if (str_is_malloc(a)) return rd_str_lit(a.ptr + i, j - i);
    return str_view(a.ptr + i, j - i);
}
RdVal rd_str_lower(RdVal s) {
    RdStr a = rd_as_str(s);
    char *p = (char *)rd_alloc((size_t)a.len + 1);
    for (int64_t i = 0; i < a.len; i++) p[i] = (char)tolower((unsigned char)a.ptr[i]);
    p[a.len] = 0;
    RdVal v; v.tag = RD_STR; v.as.s.ptr = p; v.as.s.len = a.len; v.as.s.cap = a.len + 1; return v;
}
RdVal rd_str_upper(RdVal s) {
    RdStr a = rd_as_str(s);
    char *p = (char *)rd_alloc((size_t)a.len + 1);
    for (int64_t i = 0; i < a.len; i++) p[i] = (char)toupper((unsigned char)a.ptr[i]);
    p[a.len] = 0;
    RdVal v; v.tag = RD_STR; v.as.s.ptr = p; v.as.s.len = a.len; v.as.s.cap = a.len + 1; return v;
}

static RdVal parse_i64_str(RdStr a) {
    // Parse the borrowed byte range directly without retaining a temporary
    // NUL-terminated string. Preserve strtoll's base-10 sign/space rules.
    int64_t i = 0;
    while (i < a.len && isspace((unsigned char)a.ptr[i])) i++;
    int negative = i < a.len && a.ptr[i] == '-';
    if (i < a.len && (a.ptr[i] == '+' || a.ptr[i] == '-')) i++;
    int64_t start = i;
    uint64_t limit = negative ? (uint64_t)INT64_MAX + 1 : (uint64_t)INT64_MAX;
    uint64_t cutoff = limit / 10, cutlim = limit % 10;
    uint64_t value = 0;
    while (i < a.len && a.ptr[i] >= '0' && a.ptr[i] <= '9') {
        uint64_t digit = (uint64_t)(a.ptr[i++] - '0');
        if (value > cutoff || (value == cutoff && digit > cutlim))
            return rd_err(rd_error(rd_str_lit("invalid i64", 11)));
        value = value * 10 + digit;
    }
    // Match the existing C-string parser's treatment of an embedded NUL.
    if (i == start || (i < a.len && a.ptr[i] != 0))
        return rd_err(rd_error(rd_str_lit("invalid i64", 11)));
    if (negative && value == (uint64_t)INT64_MAX + 1) return rd_ok(rd_i64(INT64_MIN));
    return rd_ok(rd_i64(negative ? -(int64_t)value : (int64_t)value));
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
    fflush(stdout);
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

static RdVal io_err(const char *prefix, const char *path) {
    char buf[512];
    snprintf(buf, sizeof buf, "%s `%s`: %s", prefix, path, strerror(errno));
    return rd_err(rd_error(rd_str_lit(buf, (int64_t)strlen(buf))));
}

RdVal rd_fs_read(RdVal path) {
    RdStr p = rd_as_str(path);
    const char *cp = rd_cstr(p);
    FILE *f = fopen(cp, "rb");
    if (!f) return io_err("cannot read", cp);
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return io_err("cannot read", cp); }
    long n = ftell(f);
    if (n < 0) { fclose(f); return io_err("cannot read", cp); }
    rewind(f);
    char *buf = (char *)rd_alloc((size_t)n + 1);
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    buf[got] = 0;
    RdVal s;
    s.tag = RD_STR;
    s.as.s.ptr = buf;
    s.as.s.len = (int64_t)got;
    s.as.s.cap = (int64_t)(((size_t)got + 1 + 7u) & ~7u);
    return rd_ok(s);
}

static RdVal write_file(RdVal path, RdVal contents, const char *mode, const char *verb) {
    RdStr p = rd_as_str(path);
    RdStr c = rd_as_str(contents);
    const char *cp = rd_cstr(p);
    FILE *f = fopen(cp, mode);
    if (!f) return io_err(verb, cp);
    size_t n = fwrite(c.ptr, 1, (size_t)c.len, f);
    fclose(f);
    if (n != (size_t)c.len) return io_err(verb, cp);
    return rd_ok(rd_void());
}

RdVal rd_fs_write(RdVal path, RdVal contents) { return write_file(path, contents, "wb", "cannot write"); }
RdVal rd_fs_append(RdVal path, RdVal contents) { return write_file(path, contents, "ab", "cannot append"); }

RdVal rd_fs_exists(RdVal path) {
    RdStr p = rd_as_str(path);
    struct stat st;
    return rd_bool(stat(rd_cstr(p), &st) == 0);
}

RdVal rd_fs_remove(RdVal path) {
    RdStr p = rd_as_str(path);
    const char *cp = rd_cstr(p);
    if (remove(cp) != 0) return io_err("cannot remove", cp);
    return rd_ok(rd_void());
}

static int mkdir_parents(const char *path) {
    char tmp[4096];
    size_t n = strlen(path);
    if (n == 0 || n >= sizeof tmp) return -1;
    memcpy(tmp, path, n + 1);
    for (size_t i = 1; i < n; i++) {
        if (tmp[i] == '/') {
            tmp[i] = 0;
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return -1;
            tmp[i] = '/';
        }
    }
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return -1;
    return 0;
}

RdVal rd_fs_mkdir(RdVal path) {
    RdStr p = rd_as_str(path);
    const char *cp = rd_cstr(p);
    if (mkdir_parents(cp) != 0) return io_err("cannot mkdir", cp);
    return rd_ok(rd_void());
}

static const char *entry_field_names[] = {"path", "is_file", "is_dir", "size"};

static RdVal entry_vals(const char *path, int is_file, int is_dir, int64_t size) {
    RdStruct *st = (RdStruct *)rd_alloc(sizeof(RdStruct));
    st->type_name = "fs.Entry";
    st->len = 4;
    st->names = entry_field_names;
    st->fields = (RdVal *)rd_alloc(sizeof(RdVal) * 4);
    RdVal e; e.tag = RD_STRUCT; e.as.st = st;
    int64_t n = (int64_t)strlen(path);
    char *copy = (char *)rd_alloc((size_t)n + 1);
    memcpy(copy, path, (size_t)n + 1);
    RdVal pv; pv.tag = RD_STR; pv.as.s.ptr = copy; pv.as.s.len = n; pv.as.s.cap = n + 1;
    st->fields[0] = pv;
    st->fields[1] = rd_bool(is_file);
    st->fields[2] = rd_bool(is_dir);
    st->fields[3] = rd_i64(size);
    return e;
}

static RdVal entry_of(const char *path) {
    struct stat st;
    int ok = stat(path, &st) == 0;
    return entry_vals(path, ok && S_ISREG(st.st_mode), ok && S_ISDIR(st.st_mode), ok ? (int64_t)st.st_size : 0);
}

/* Keep only entry pointers while walking. Growing a boxed list in the
 * arena would retain every superseded buffer for the rest of the run. */
typedef struct {
    RdStruct **items;
    size_t len, cap;
} WalkEntries;

static void walk_push(WalkEntries *entries, RdVal entry) {
    if (entries->len == entries->cap) {
        /* The final boxed array must fit rd_alloc_unlocked's ~7u mask.
         * Its elements are larger than the temporary pointers. */
        if (entries->cap > (size_t)~7u / sizeof(RdVal) / 2) rd_abort("out of memory");
        size_t cap = entries->cap ? entries->cap * 2 : 4;
        RdStruct **items = realloc(entries->items, cap * sizeof(*items));
        if (!items) rd_abort("out of memory");
        entries->items = items;
        entries->cap = cap;
    }
    entries->items[entries->len++] = entry.as.st;
}

static int walk_open_flags(int nofollow) {
    int flags = O_RDONLY | O_CLOEXEC;
#ifdef O_DIRECTORY
    flags |= O_DIRECTORY;
#endif
    if (nofollow) flags |= O_NOFOLLOW;
    return flags;
}

static void walk_into(WalkEntries *entries, const char *path, int known_dir);
static void walk_read_dir(WalkEntries *entries, DIR *d, const char *path);

/* Stat a child through the open directory fd so the kernel does not
 * re-resolve the full path for every file. */
static int walk_stat_child(int dfd, const char *name, const char *child, struct stat *st, int nofollow) {
    if (dfd >= 0) return fstatat(dfd, name, st, nofollow ? AT_SYMLINK_NOFOLLOW : 0) == 0;
    return (nofollow ? lstat(child, st) : stat(child, st)) == 0;
}

static void walk_open_child_dir(WalkEntries *entries, int dfd, const char *name, const char *child) {
    int cfd = dfd >= 0 ? openat(dfd, name, walk_open_flags(1)) : -1;
    if (cfd >= 0) {
        struct stat st;
        int have_stat = fstat(cfd, &st) == 0;
        walk_push(entries, entry_vals(child, 0, 1, have_stat ? (int64_t)st.st_size : 0));
        DIR *d = fdopendir(cfd);
        if (!d) {
            close(cfd);
            return;
        }
        walk_read_dir(entries, d, child);
        closedir(d);
        return;
    }
    struct stat cst;
    int ok = walk_stat_child(dfd, name, child, &cst, 1);
    walk_push(entries, entry_vals(child, 0, 1, ok ? (int64_t)cst.st_size : 0));
}

static void walk_read_dir(WalkEntries *entries, DIR *d, const char *path) {
    int dfd = dirfd(d);
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        char child[4096];
        snprintf(child, sizeof child, "%s/%s", path, ent->d_name);
#ifdef DT_DIR
        if (ent->d_type == DT_DIR) {
            walk_open_child_dir(entries, dfd, ent->d_name, child);
            continue;
        }
        if (ent->d_type == DT_REG) {
            struct stat cst;
            int ok = walk_stat_child(dfd, ent->d_name, child, &cst, 0);
            walk_push(entries, entry_vals(child, 1, 0, ok ? (int64_t)cst.st_size : 0));
            continue;
        }
        if (ent->d_type != DT_UNKNOWN) {
            struct stat cst;
            int ok = walk_stat_child(dfd, ent->d_name, child, &cst, 0);
            walk_push(entries, entry_vals(child, 0, 0, ok ? (int64_t)cst.st_size : 0));
            continue;
        }
        /* Unknown type: classify without following so a symlink loop cannot recurse. */
        {
            struct stat cst;
            int ok = walk_stat_child(dfd, ent->d_name, child, &cst, 1);
            if (ok && S_ISLNK(cst.st_mode)) {
                int followed = walk_stat_child(dfd, ent->d_name, child, &cst, 0);
                walk_push(entries, entry_vals(child, 0, 0, followed ? (int64_t)cst.st_size : 0));
                continue;
            }
            if (ok && S_ISDIR(cst.st_mode)) {
                walk_open_child_dir(entries, dfd, ent->d_name, child);
                continue;
            }
            walk_push(
                entries,
                entry_vals(child, ok && S_ISREG(cst.st_mode), 0, ok ? (int64_t)cst.st_size : 0)
            );
            continue;
        }
#endif
        walk_into(entries, child, 0);
    }
}

static void walk_listed_dir(WalkEntries *entries, int fd, const char *path) {
    struct stat st;
    int have_stat = fstat(fd, &st) == 0;
    walk_push(entries, entry_vals(path, 0, 1, have_stat ? (int64_t)st.st_size : 0));
    DIR *d = fdopendir(fd);
    if (!d) {
        close(fd);
        return;
    }
    walk_read_dir(entries, d, path);
    closedir(d);
}

static void walk_into(WalkEntries *entries, const char *path, int known_dir) {
    struct stat st;
    int have_stat = stat(path, &st) == 0;
    if (!known_dir) {
        walk_push(
            entries,
            entry_vals(
                path,
                have_stat && S_ISREG(st.st_mode),
                have_stat && S_ISDIR(st.st_mode),
                have_stat ? (int64_t)st.st_size : 0
            )
        );
        if (!have_stat || !S_ISDIR(st.st_mode)) return;
        int fd = open(path, walk_open_flags(0));
        if (fd < 0) return;
        DIR *d = fdopendir(fd);
        if (!d) {
            close(fd);
            return;
        }
        walk_read_dir(entries, d, path);
        closedir(d);
        return;
    }
    int fd = open(path, walk_open_flags(0));
    if (fd >= 0) walk_listed_dir(entries, fd, path);
    else walk_push(entries, entry_vals(path, 0, 1, have_stat ? (int64_t)st.st_size : 0));
}

static int entry_path_cmp(const void *a, const void *b) {
    const RdStruct *x = *(RdStruct *const *)a;
    const RdStruct *y = *(RdStruct *const *)b;
    /* entry_vals always puts the NUL-terminated path first. */
    return strcmp(x->fields[0].as.s.ptr, y->fields[0].as.s.ptr);
}

RdVal rd_fs_walk(RdVal path) {
    RdStr p = rd_as_str(path);
    struct stat st;
    const char *cp = rd_cstr(p);
    if (stat(cp, &st) != 0) return io_err("cannot walk", cp);
    WalkEntries entries = {0};
    walk_into(&entries, cp, S_ISDIR(st.st_mode));
    qsort(entries.items, entries.len, sizeof(*entries.items), entry_path_cmp);

    RdVal list = rd_list_new();
    RdList *l = list.as.list;
    l->data = rd_alloc(entries.cap * sizeof(*l->data));
    l->cap = (int64_t)entries.cap;
    l->len = (int64_t)entries.len;
    for (size_t i = 0; i < entries.len; i++) {
        l->data[i].tag = RD_STRUCT;
        l->data[i].as.st = entries.items[i];
    }
    free(entries.items);
    return rd_ok(list);
}

RdVal rd_env_args(void) {
    RdVal out = rd_list_new();
    for (int i = 1; i < g_argc; i++) {
        rd_list_push(out, rd_str_lit(g_argv[i], (int64_t)strlen(g_argv[i])));
    }
    return out;
}

RdVal rd_env_get(RdVal name) {
    RdStr n = rd_as_str(name);
    const char *cn = rd_cstr(n);
    const char *v = getenv(cn);
    if (!v) {
        char buf[256];
        snprintf(buf, sizeof buf, "environment variable `%s` is unset", cn);
        return rd_err(rd_error(rd_str_lit(buf, (int64_t)strlen(buf))));
    }
    return rd_ok(rd_str_lit(v, (int64_t)strlen(v)));
}

RdVal rd_env_get_or(RdVal name, RdVal def) {
    RdStr n = rd_as_str(name);
    const char *v = getenv(rd_cstr(n));
    if (!v) return def;
    return rd_str_lit(v, (int64_t)strlen(v));
}

RdVal rd_env_cwd(void) {
    char buf[4096];
    if (!getcwd(buf, sizeof buf)) return io_err("cannot read cwd", ".");
    return rd_ok(rd_str_lit(buf, (int64_t)strlen(buf)));
}
static int proc_pipe(int fds[2]) {
    if (pipe(fds) != 0) return -1;
    if (fcntl(fds[0], F_SETFD, FD_CLOEXEC) == -1 || fcntl(fds[1], F_SETFD, FD_CLOEXEC) == -1) {
        close(fds[0]);
        close(fds[1]);
        return -1;
    }
    return 0;
}

static void proc_close_pipe(int fds[2]) {
    close(fds[0]);
    close(fds[1]);
}

enum { PROC_FD_CLOSE_CAP = 65536 };

/* Fallback only. Darwin uses posix_spawn; Linux prefers close_range.
 * Never walk RLIM_INFINITY or a multi-million soft limit. */
static int proc_fd_limit(void) {
    struct rlimit nofile;
    if (getrlimit(RLIMIT_NOFILE, &nofile) != 0 || nofile.rlim_cur < 3 ||
        nofile.rlim_cur == RLIM_INFINITY || nofile.rlim_cur > PROC_FD_CLOSE_CAP)
        return PROC_FD_CLOSE_CAP;
    return (int)nofile.rlim_cur;
}

/* Close every fd above stderr. fork+exec must not leak the parent's files,
 * sockets, or pipes into the child. Only async-signal-safe calls: this can
 * run in a multithreaded process between fork and exec. */
static void proc_close_extra_fds(int max_fd) {
#if defined(__linux__) && defined(__NR_close_range)
    if (syscall(__NR_close_range, 3u, ~0u, 0) == 0) return;
#endif
    if (max_fd > PROC_FD_CLOSE_CAP) max_fd = PROC_FD_CLOSE_CAP;
    if (max_fd < 3) max_fd = 3;
    int fd;
    for (fd = 3; fd < max_fd; fd++) close(fd);
}

static pid_t proc_fork_exec(char **argv, int outp[2], int errp[2]) {
    int max_fd = proc_fd_limit();
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        if (dup2(outp[1], STDOUT_FILENO) < 0 || dup2(errp[1], STDERR_FILENO) < 0) _exit(127);
        proc_close_extra_fds(max_fd);
        execvp(argv[0], argv);
        _exit(127);
    }
    return pid;
}

#if defined(__APPLE__)
static int proc_actions_close(posix_spawn_file_actions_t *fa, int fd) {
    if (fd <= STDERR_FILENO) return 0;
    return posix_spawn_file_actions_addclose(fa, fd);
}

/* CLOEXEC_DEFAULT marks every inherited fd close-on-exec except those the
 * file actions create or modify (here, stdout and stderr). */
static pid_t proc_spawn_exec(char **argv, int outp[2], int errp[2]) {
    posix_spawnattr_t attr;
    posix_spawn_file_actions_t fa;
    if (posix_spawnattr_init(&attr) != 0) return -1;
    if (posix_spawnattr_setflags(&attr, (short)POSIX_SPAWN_CLOEXEC_DEFAULT) != 0) {
        posix_spawnattr_destroy(&attr);
        return -1;
    }
    if (posix_spawn_file_actions_init(&fa) != 0) {
        posix_spawnattr_destroy(&attr);
        return -1;
    }
    /* CLOEXEC_DEFAULT would otherwise close stdin at exec. dup2 to self keeps it. */
    int err = posix_spawn_file_actions_adddup2(&fa, STDIN_FILENO, STDIN_FILENO);
    if (!err) err = posix_spawn_file_actions_adddup2(&fa, outp[1], STDOUT_FILENO);
    if (!err) err = posix_spawn_file_actions_adddup2(&fa, errp[1], STDERR_FILENO);
    if (!err) err = proc_actions_close(&fa, outp[0]);
    if (!err) err = proc_actions_close(&fa, outp[1]);
    if (!err) err = proc_actions_close(&fa, errp[0]);
    if (!err) err = proc_actions_close(&fa, errp[1]);
    pid_t pid = -1;
    if (!err) err = posix_spawnp(&pid, argv[0], &fa, &attr, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&attr);
    if (err) {
        errno = err;
        return -1;
    }
    return pid;
}
#endif

static pid_t proc_exec(char **argv, int outp[2], int errp[2]) {
#if defined(__APPLE__)
    pid_t pid = proc_spawn_exec(argv, outp, errp);
    if (pid >= 0) return pid;
#endif
    return proc_fork_exec(argv, outp, errp);
}

static char *read_fd_all(int fd, int64_t *out_len) {
    size_t cap = 256, len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) rd_abort("out of memory");
    for (;;) {
        if (len == cap) {
            cap *= 2;
            char *n = (char *)realloc(buf, cap);
            if (!n) rd_abort("out of memory");
            buf = n;
        }
        ssize_t n = read(fd, buf + len, cap - len);
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (n == 0) break;
        len += (size_t)n;
    }
    *out_len = (int64_t)len;
    return buf;
}

RdVal rd_proc_run(RdVal args) {
    if (args.tag != RD_LIST || args.as.list->len < 1) {
        return rd_err(rd_error(rd_str_lit("proc.run needs a non-empty argument list", 39)));
    }
    list_ensure_boxed(args.as.list);
    int64_t n = args.as.list->len;
    char **argv = (char **)rd_alloc(sizeof(char *) * (size_t)(n + 1));
    for (int64_t i = 0; i < n; i++) {
        RdVal a = args.as.list->data[i];
        if (a.tag != RD_STR) return rd_err(rd_error(rd_str_lit("proc.run arguments must be str", 30)));
        argv[i] = (char *)rd_cstr(a.as.s);
    }
    argv[n] = NULL;

    int outp[2], errp[2];
    if (proc_pipe(outp) != 0) {
        return rd_err(rd_error(rd_str_lit("proc.run failed to create pipes", 31)));
    }
    if (proc_pipe(errp) != 0) {
        proc_close_pipe(outp);
        return rd_err(rd_error(rd_str_lit("proc.run failed to create pipes", 31)));
    }
    pid_t pid = proc_exec(argv, outp, errp);
    if (pid < 0) {
        proc_close_pipe(outp);
        proc_close_pipe(errp);
        return rd_err(rd_error(rd_str_lit("proc.run failed to fork", 23)));
    }
    close(outp[1]);
    close(errp[1]);
    int64_t out_len = 0, err_len = 0;
    char *out_buf = read_fd_all(outp[0], &out_len);
    char *err_buf = read_fd_all(errp[0], &err_len);
    close(outp[0]);
    close(errp[0]);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            free(out_buf);
            free(err_buf);
            return rd_err(rd_error(rd_str_lit("proc.run failed to wait", 24)));
        }
    }
    int code = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
    RdVal stdout_s = rd_str_lit(out_buf, out_len);
    RdVal stderr_s = rd_str_lit(err_buf, err_len);
    free(out_buf);
    free(err_buf);
    if (code != 0) {
        char buf[256];
        snprintf(buf, sizeof buf, "command exited with status %d: %.*s", code, (int)stderr_s.as.s.len, stderr_s.as.s.ptr);
        return rd_err(rd_error(rd_str_lit(buf, (int64_t)strlen(buf))));
    }
    RdVal out = rd_struct_new("proc.Output", 3);
    rd_struct_set(out, 0, "stdout", stdout_s);
    rd_struct_set(out, 1, "stderr", stderr_s);
    rd_struct_set(out, 2, "status", rd_i64(code));
    return rd_ok(out);
}

RdVal rd_time_sleep(RdVal d) {
    int64_t ms = rd_as_i64(d);
    if (ms < 0) ms = 0;
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000;
    nanosleep(&ts, NULL);
    return rd_void();
}

RdVal rd_time_now_ms(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return rd_i64((int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000);
}
RdVal rd_time_duration_ms(RdVal d) {
    return rd_i64(rd_as_i64(d));
}
#ifdef RD_WITH_CURL
typedef struct {
    char *data;
    size_t len;
    size_t cap;
} HttpBuf;

static pthread_once_t curl_once = PTHREAD_ONCE_INIT;
static __thread CURL *tls_curl = NULL;

static void curl_boot(void) {
    curl_global_init(CURL_GLOBAL_DEFAULT);
}

static size_t http_write(char *ptr, size_t size, size_t nmemb, void *userdata) {
    HttpBuf *buf = (HttpBuf *)userdata;
    if (size != 0 && nmemb > SIZE_MAX / size) return 0;
    size_t n = size * nmemb;
    if (n > SIZE_MAX - buf->len - 1) return 0;
    if (buf->len + n + 1 > buf->cap) {
        size_t cap = buf->cap ? buf->cap : 256;
        while (cap < buf->len + n + 1) {
            if (cap > SIZE_MAX / 2) {
                cap = buf->len + n + 1;
                break;
            }
            cap *= 2;
        }
        char *next = (char *)realloc(buf->data, cap);
        if (!next) return 0;
        buf->data = next;
        buf->cap = cap;
    }
    memcpy(buf->data + buf->len, ptr, n);
    buf->len += n;
    buf->data[buf->len] = 0;
    return n;
}

#ifdef RD_TEST_HTTP_WRITE
size_t rd_test_http_write(char *ptr, size_t size, size_t nmemb, void *userdata) {
    return http_write(ptr, size, nmemb, userdata);
}
#endif

static CURL *http_handle(void) {
    pthread_once(&curl_once, curl_boot);
    if (!tls_curl) {
        tls_curl = curl_easy_init();
    } else {
        curl_easy_reset(tls_curl);
    }
    return tls_curl;
}

static RdVal http_request(RdVal url, int is_post, RdVal body, int64_t timeout_ms) {
    RdStr u = rd_as_str(url);
    CURL *curl = http_handle();
    if (!curl) return rd_err(rd_error(rd_str_lit("http client failed to start", 27)));
    HttpBuf buf = {0};
    struct curl_slist *headers = NULL;
    curl_easy_setopt(curl, CURLOPT_URL, rd_cstr(u));
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 10L);
#ifdef CURLOPT_PROTOCOLS_STR
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
#else
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS, (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
#endif
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, http_write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &buf);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, RD_USER_AGENT);
    if (timeout_ms < 1) timeout_ms = 1;
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, (long)timeout_ms);
    if (is_post) {
        RdStr b = rd_as_str(body);
        headers = curl_slist_append(headers, "Content-Type: text/plain");
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, b.ptr);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)b.len);
    }
    CURLcode rc = curl_easy_perform(curl);
    if (headers) curl_slist_free_all(headers);
    if (rc != CURLE_OK) {
        free(buf.data);
        const char *msg = curl_easy_strerror(rc);
        return rd_err(rd_error(rd_str_lit(msg, (int64_t)strlen(msg))));
    }
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    RdVal body_s = rd_str_lit(buf.data ? buf.data : "", (int64_t)buf.len);
    free(buf.data);
    RdVal resp = rd_struct_new("http.Response", 3);
    rd_struct_set(resp, 0, "status", rd_i64((int64_t)status));
    rd_struct_set(resp, 1, "body", body_s);
    rd_struct_set(resp, 2, "ok", rd_bool(status >= 200 && status <= 299));
    return rd_ok(resp);
}

RdVal rd_http_get(RdVal url) { return http_request(url, 0, rd_void(), 30000); }
RdVal rd_http_get_timeout(RdVal url, RdVal timeout) { return http_request(url, 0, rd_void(), rd_as_i64(timeout)); }
RdVal rd_http_post(RdVal url, RdVal body) { return http_request(url, 1, body, 30000); }
RdVal rd_http_post_timeout(RdVal url, RdVal body, RdVal timeout) { return http_request(url, 1, body, rd_as_i64(timeout)); }
#else
RdVal rd_http_get(RdVal url) { (void)url; rd_abort("HTTP support was not linked into this program"); return rd_void(); }
RdVal rd_http_get_timeout(RdVal url, RdVal timeout) { (void)url; (void)timeout; rd_abort("HTTP support was not linked into this program"); return rd_void(); }
RdVal rd_http_post(RdVal url, RdVal body) { (void)url; (void)body; rd_abort("HTTP support was not linked into this program"); return rd_void(); }
RdVal rd_http_post_timeout(RdVal url, RdVal body, RdVal timeout) { (void)url; (void)body; (void)timeout; rd_abort("HTTP support was not linked into this program"); return rd_void(); }
#endif

typedef RdVal (*RdFn1)(RdVal);

/* Like the main arena, worker blocks live for the process (SPEC §11).
 * Results, mutated arguments and unjoined children can all refer to them.
 * Give a new worker exclusive use of one block's unused tail. Never reset
 * len or touch existing allocations, even for a scalar task result. */
static pthread_mutex_t worker_lock = PTHREAD_MUTEX_INITIALIZER;
static ArenaBlock *worker_blocks;

static void worker_enter(void) {
    pthread_mutex_lock(&worker_lock);
    arena_head = worker_blocks;
    if (arena_head) {
        worker_blocks = arena_head->next;
        arena_head->next = NULL;
    }
    pthread_mutex_unlock(&worker_lock);
}

static void worker_leave(void) {
    if (arena_head) {
        ArenaBlock *last = arena_head;
        while (last->next) last = last->next;
        pthread_mutex_lock(&worker_lock);
        last->next = worker_blocks;
        worker_blocks = arena_head;
        pthread_mutex_unlock(&worker_lock);
        arena_head = NULL;
        arena_last = NULL;
        arena_last_n = 0;
    }
}

typedef struct {
    pthread_t thread;
    RdFn1 fn;
    RdVal arg;
    RdVal result;
    int done;
} RdTask;

static void *task_trampoline(void *p) {
    RdTask *t = (RdTask *)p;
    worker_enter();
    t->result = t->fn(t->arg);
    t->done = 1;
    worker_leave();
    return NULL;
}

RdVal rd_task_spawn(RdFn1 fn, RdVal arg) {
    RdTask *t = (RdTask *)rd_alloc(sizeof(RdTask));
    t->fn = fn;
    t->arg = arg;
    t->done = 0;
    t->result = rd_void();
    if (pthread_create(&t->thread, NULL, task_trampoline, t) != 0) {
        rd_abort("task.spawn failed to start a thread");
    }
    RdVal v = rd_struct_new("task.Handle", 1);
    rd_struct_set(v, 0, "ptr", rd_i64((int64_t)(intptr_t)t));
    return v;
}

RdVal rd_task_join(RdVal handle) {
    int64_t ptr = rd_struct_get(handle, "ptr").as.i;
    RdTask *t = (RdTask *)(intptr_t)ptr;
    pthread_join(t->thread, NULL);
    return t->result;
}

typedef struct {
    RdVal *in;
    RdVal *out;
    int64_t n;
    RdFn1 fn;
    atomic_llong next;
} RdMapJob;

static void map_items(RdMapJob *job) {
    for (;;) {
        int64_t i = (int64_t)atomic_fetch_add(&job->next, 1);
        if (i >= job->n) break;
        job->out[i] = job->fn(job->in[i]);
    }
}

static void *map_worker(void *p) {
    worker_enter();
    map_items(p);
    worker_leave();
    return NULL;
}

RdVal rd_task_map(RdVal list, RdFn1 fn, RdVal workers) {
    if (list.tag != RD_LIST) rd_abort("task.map needs a list");
    list_ensure_boxed(list.as.list);
    int64_t n = list.as.list->len;
    RdVal out = rd_list_new();
    if (n == 0) return out;
    RdVal *results = (RdVal *)rd_alloc(sizeof(RdVal) * (size_t)n);
    RdMapJob job;
    job.in = list.as.list->data;
    job.out = results;
    job.n = n;
    job.fn = fn;
    atomic_store(&job.next, 0);
    long ncpu = sysconf(_SC_NPROCESSORS_ONLN);
    if (ncpu < 1) ncpu = 1;
    int64_t want = workers.tag == RD_I64 ? workers.as.i : 0;
    if (want < 0) rd_abort("task.map workers must be >= 0");
    int64_t limit = want > 0 ? want : (int64_t)ncpu;
    int64_t nworkers = n < limit ? n : limit;
    if (nworkers < 1) nworkers = 1;
    pthread_t *threads = (pthread_t *)rd_alloc(sizeof(pthread_t) * (size_t)nworkers);
    int64_t started = 0;
    for (int64_t i = 0; i < nworkers; i++) {
        if (pthread_create(&threads[i], NULL, map_worker, &job) != 0) break;
        started++;
    }
    for (int64_t i = 0; i < started; i++) pthread_join(threads[i], NULL);
    /* The fallback runs on the caller's existing arena, possibly nested. */
    map_items(&job);
    for (int64_t i = 0; i < n; i++) rd_list_push(out, results[i]);
    return out;
}
typedef RdJson JsonParser;

typedef enum {
    JT_ANY = 0,
    JT_STR,
    JT_I64,
    JT_F64,
    JT_BOOL,
    JT_LIST,
    JT_MAP,
    JT_STRUCT
} JsonKind;

typedef struct JsonType JsonType;

typedef struct {
    const char *name;
    int64_t name_len;
    JsonType *ty;
} JsonField;

struct JsonType {
    JsonKind kind;
    const char *struct_name;
    JsonField *fields;
    int64_t nfields;
    JsonType *inner;
    const char *desc;
};

static JsonType *json_type_cache[64];
static int json_type_cache_n = 0;

enum { JSON_MAX_DEPTH = 256 };

static int json_enter(JsonParser *j) {
    if (j->err) return 0;
    if (j->depth >= JSON_MAX_DEPTH) {
        j->err = "json: nesting is too deep\nfix: reduce nested arrays or objects";
        return 0;
    }
    j->depth++;
    return 1;
}

static void json_leave(JsonParser *j) {
    if (j->depth > 0) j->depth--;
}

static void json_skip(JsonParser *j) {
    while (*j->p == ' ' || *j->p == '\n' || *j->p == '\t' || *j->p == '\r') j->p++;
}

static const char *json_kind_name(JsonParser *j) {
    json_skip(j);
    if (!*j->p) return "end";
    if (*j->p == '"') return "str";
    if (*j->p == '{') return "object";
    if (*j->p == '[') return "array";
    if (*j->p == 't' || *j->p == 'f') return "bool";
    if (*j->p == 'n') return "null";
    if (*j->p == '-' || (*j->p >= '0' && *j->p <= '9')) return "number";
    return "invalid";
}

static void json_path_mark(JsonParser *j) {
    if (j->path_depth < 32) j->path_mark[j->path_depth++] = j->path_len;
}

static void json_path_append(JsonParser *j, const char *text, int64_t len) {
    if (len < 0) len = 0;
    if (j->path_len + (int)len >= (int)sizeof j->path) return;
    memcpy(j->path + j->path_len, text, (size_t)len);
    j->path_len += (int)len;
    j->path[j->path_len] = 0;
}

void rd_json_path_field(RdJson *j, const char *name, int64_t len) {
    json_path_mark(j);
    if (j->path_len > 0 && j->path[j->path_len - 1] != '[') json_path_append(j, ".", 1);
    json_path_append(j, name, len);
}

void rd_json_path_index(RdJson *j, int64_t index) {
    char buf[32];
    int n = snprintf(buf, sizeof buf, "[%lld]", (long long)index);
    json_path_mark(j);
    json_path_append(j, buf, n);
}

void rd_json_path_pop(RdJson *j) {
    if (j->path_depth <= 0) return;
    j->path_len = j->path_mark[--j->path_depth];
    j->path[j->path_len] = 0;
}

static void json_set_err(JsonParser *j, const char *msg) {
    if (j->err) return;
    size_t n = strlen(msg) + 1;
    char *buf = (char *)malloc(n);
    if (!buf) {
        j->err = msg;
        return;
    }
    memcpy(buf, msg, n);
    free(j->err_buf);
    j->err_buf = buf;
    j->err = buf;
}

void rd_json_fail_got(RdJson *j, const char *expected, const char *got) {
    if (j->err) return;
    const char *fix = strcmp(got, "null") == 0
        ? "omit the field from the struct so a null extra value is ignored"
        : "change the declared type to match the JSON value";
    char msg[512];
    if (j->path_len > 0) {
        snprintf(msg, sizeof msg, "json: field %s: expected %s, got %s\nfix: %s", j->path, expected, got, fix);
    } else {
        snprintf(msg, sizeof msg, "json: expected %s, got %s\nfix: %s", expected, got, fix);
    }
    json_set_err(j, msg);
}

void rd_json_fail(RdJson *j, const char *expected) {
    rd_json_fail_got(j, expected, json_kind_name(j));
}

void rd_json_fail_missing(RdJson *j, const char *field, int64_t len) {
    if (j->err) return;
    char name[128];
    if (len < 0) len = 0;
    if (len >= (int64_t)sizeof name) len = (int64_t)sizeof name - 1;
    memcpy(name, field, (size_t)len);
    name[len] = 0;
    rd_json_path_field(j, name, len);
    char msg[512];
    snprintf(msg, sizeof msg, "json: field %s: missing\nfix: add the missing field to the JSON object", j->path);
    rd_json_path_pop(j);
    json_set_err(j, msg);
}

static int json_eat(JsonParser *j, char c) {
    json_skip(j);
    if (*j->p == c) { j->p++; return 1; }
    return 0;
}

static RdVal json_parse_typed(JsonParser *j, JsonType *ty);
static void json_skip_value(JsonParser *j);

static RdVal json_str_from_buf(char *buf, int64_t n) {
    buf[n] = 0;
    RdVal v;
    v.tag = RD_STR;
    v.as.s.ptr = buf;
    v.as.s.len = n;
    v.as.s.cap = (int64_t)(((size_t)n + 1 + 7u) & ~7u);
    return v;
}

static RdVal json_parse_str(JsonParser *j) {
    json_skip(j);
    if (*j->p != '"') { rd_json_fail(j, "str"); return rd_void(); }
    const char *start = j->p + 1;
    const char *p = start;
    int64_t decoded = 0;
    int escaped = 0;
    while (*p && *p != '"') {
        if (*p == '\\') {
            escaped = 1;
            p++;
            if (!*p) break;
            p++;
            decoded++;
        } else {
            p++;
            decoded++;
        }
    }
    if (*p != '"') { j->err = "unterminated JSON string"; return rd_void(); }
    char *buf = (char *)rd_alloc((size_t)decoded + 1);
    if (!escaped) {
        if (decoded > 0) memcpy(buf, start, (size_t)decoded);
    } else {
        const char *q = start;
        int64_t n = 0;
        while (q < p) {
            if (*q == '\\') {
                q++;
                switch (*q) {
                    case '"': buf[n++] = '"'; break;
                    case '\\': buf[n++] = '\\'; break;
                    case '/': buf[n++] = '/'; break;
                    case 'n': buf[n++] = '\n'; break;
                    case 't': buf[n++] = '\t'; break;
                    case 'r': buf[n++] = '\r'; break;
                    default: buf[n++] = *q; break;
                }
            } else {
                buf[n++] = *q;
            }
            q++;
        }
        decoded = n;
    }
    j->p = p + 1;
    return json_str_from_buf(buf, decoded);
}

static void json_skip_string(JsonParser *j) {
    json_skip(j);
    if (*j->p != '"') { j->err = "expected JSON string"; return; }
    j->p++;
    while (*j->p && *j->p != '"') {
        if (*j->p == '\\') {
            j->p++;
            if (!*j->p) break;
        }
        j->p++;
    }
    if (*j->p != '"') { j->err = "unterminated JSON string"; return; }
    j->p++;
}

static void json_skip_value(JsonParser *j) {
    json_skip(j);
    if (*j->p == '"') { json_skip_string(j); return; }
    if (*j->p == 't' && strncmp(j->p, "true", 4) == 0) { j->p += 4; return; }
    if (*j->p == 'f' && strncmp(j->p, "false", 5) == 0) { j->p += 5; return; }
    if (*j->p == 'n' && strncmp(j->p, "null", 4) == 0) { j->p += 4; return; }
    if (*j->p == '-' || (*j->p >= '0' && *j->p <= '9')) {
        char *end = NULL;
        strtod(j->p, &end);
        if (end == j->p) { j->err = "invalid JSON number"; return; }
        j->p = end;
        return;
    }
    if (*j->p == '[') {
        if (!json_enter(j)) return;
        j->p++;
        json_skip(j);
        if (*j->p == ']') { j->p++; json_leave(j); return; }
        for (;;) {
            json_skip_value(j);
            if (j->err) { json_leave(j); return; }
            json_skip(j);
            if (*j->p == ',') { j->p++; continue; }
            if (*j->p == ']') { j->p++; json_leave(j); return; }
            j->err = "expected `,` or `]` in JSON array";
            json_leave(j);
            return;
        }
    }
    if (*j->p == '{') {
        if (!json_enter(j)) return;
        j->p++;
        json_skip(j);
        if (*j->p == '}') { j->p++; json_leave(j); return; }
        for (;;) {
            json_skip_string(j);
            if (j->err) { json_leave(j); return; }
            if (!json_eat(j, ':')) { j->err = "expected `:` in JSON object"; json_leave(j); return; }
            json_skip_value(j);
            if (j->err) { json_leave(j); return; }
            json_skip(j);
            if (*j->p == ',') { j->p++; continue; }
            if (*j->p == '}') { j->p++; json_leave(j); return; }
            j->err = "expected `,` or `}` in JSON object";
            json_leave(j);
            return;
        }
    }
    j->err = "invalid JSON";
}

static JsonType *json_type_any(void) {
    static JsonType any = { JT_ANY, NULL, NULL, 0, NULL, "any" };
    return &any;
}

static char *json_dup_n(const char *s, int64_t n) {
    char *p = (char *)rd_alloc((size_t)n + 1);
    if (n > 0) memcpy(p, s, (size_t)n);
    p[n] = 0;
    return p;
}

static JsonType *json_compile_desc(const char *desc);

static JsonType *json_compile_desc_n(const char *desc, size_t len) {
    char *tmp = json_dup_n(desc, (int64_t)len);
    return json_compile_desc(tmp);
}

static JsonType *json_compile_desc(const char *desc) {
    if (!desc || !*desc || strcmp(desc, "any") == 0) return json_type_any();
    for (int i = 0; i < json_type_cache_n; i++) {
        if (json_type_cache[i]->desc == desc || strcmp(json_type_cache[i]->desc, desc) == 0) {
            return json_type_cache[i];
        }
    }
    JsonType *ty = (JsonType *)rd_alloc(sizeof(JsonType));
    ty->kind = JT_ANY;
    ty->struct_name = NULL;
    ty->fields = NULL;
    ty->nfields = 0;
    ty->inner = NULL;
    ty->desc = desc;
    if (json_type_cache_n < 64) json_type_cache[json_type_cache_n++] = ty;

    if (strcmp(desc, "str") == 0) { ty->kind = JT_STR; return ty; }
    if (strcmp(desc, "i64") == 0) { ty->kind = JT_I64; return ty; }
    if (strcmp(desc, "f64") == 0) { ty->kind = JT_F64; return ty; }
    if (strcmp(desc, "bool") == 0) { ty->kind = JT_BOOL; return ty; }
    if (desc[0] == '[') {
        size_t len = strlen(desc);
        ty->kind = JT_LIST;
        if (len >= 2 && desc[len - 1] == ']') ty->inner = json_compile_desc_n(desc + 1, len - 2);
        else ty->inner = json_type_any();
        return ty;
    }
    if (desc[0] == '{') {
        const char *colon = strchr(desc, ':');
        const char *end = strrchr(desc, '}');
        ty->kind = JT_MAP;
        if (colon && end && end > colon) ty->inner = json_compile_desc_n(colon + 1, (size_t)(end - colon - 1));
        else ty->inner = json_type_any();
        return ty;
    }
    if (strncmp(desc, "struct:", 7) == 0) {
        ty->kind = JT_STRUCT;
        const char *p = desc + 7;
        const char *colon = strchr(p, ':');
        const char *fields = "";
        if (colon) {
            ty->struct_name = json_dup_n(p, (int64_t)(colon - p));
            fields = colon + 1;
            if (*fields == '(') {
                fields++;
                size_t flen = strlen(fields);
                if (flen > 0 && fields[flen - 1] == ')') {
                    fields = json_dup_n(fields, (int64_t)(flen - 1));
                }
            }
        } else {
            ty->struct_name = json_dup_n(p, (int64_t)strlen(p));
        }
        int64_t n = 0;
        if (*fields) {
            n = 1;
            int depth = 0;
            for (const char *p2 = fields; *p2; p2++) {
                if (*p2 == '[' || *p2 == '{' || *p2 == '<' || *p2 == '(') depth++;
                else if (*p2 == ']' || *p2 == '}' || *p2 == '>' || *p2 == ')') depth--;
                else if (*p2 == ';' && depth == 0) n++;
            }
        }
        ty->nfields = n;
        if (n > 0) ty->fields = (JsonField *)rd_alloc(sizeof(JsonField) * (size_t)n);
        int64_t i = 0;
        const char *q = fields;
        while (*q && i < n) {
            const char *eq = strchr(q, '=');
            if (!eq) break;
            ty->fields[i].name = json_dup_n(q, (int64_t)(eq - q));
            ty->fields[i].name_len = (int64_t)(eq - q);
            const char *type_start = eq + 1;
            const char *comma = NULL;
            int depth = 0;
            for (const char *p2 = type_start; *p2; p2++) {
                if (*p2 == '[' || *p2 == '{' || *p2 == '<' || *p2 == '(') depth++;
                else if (*p2 == ']' || *p2 == '}' || *p2 == '>' || *p2 == ')') depth--;
                else if (*p2 == ';' && depth == 0) { comma = p2; break; }
            }
            if (comma) ty->fields[i].ty = json_compile_desc_n(type_start, (size_t)(comma - type_start));
            else ty->fields[i].ty = json_compile_desc(type_start);
            i++;
            q = comma ? comma + 1 : q + strlen(q);
        }
        ty->nfields = i;
        return ty;
    }
    return ty;
}

static RdVal json_parse_number(JsonParser *j, JsonType *ty) {
    char *end = NULL;
    if (ty->kind == JT_F64) {
        double v = strtod(j->p, &end);
        if (end == j->p) { j->err = "invalid JSON number"; return rd_void(); }
        j->p = end;
        return rd_f64(v);
    }
    const char *start = j->p;
    long long v = strtoll(j->p, &end, 10);
    if (end == j->p) { j->err = "invalid JSON number"; return rd_void(); }
    int is_float = (*end == '.' || *end == 'e' || *end == 'E');
    if (is_float) {
        double fv = strtod(start, &end);
        j->p = end;
        if (ty->kind == JT_ANY) return rd_f64(fv);
        rd_json_fail_got(j, ty->desc ? ty->desc : "value", "number");
        return rd_void();
    }
    j->p = end;
    if (ty->kind == JT_I64 || ty->kind == JT_ANY) return rd_i64((int64_t)v);
    if (ty->kind == JT_F64) return rd_f64((double)v);
    rd_json_fail_got(j, ty->desc ? ty->desc : "value", "number");
    return rd_void();
}

static RdVal json_parse_struct(JsonParser *j, JsonType *ty) {
    if (!json_eat(j, '{')) { rd_json_fail(j, "object"); return rd_void(); }
    if (!json_enter(j)) return rd_void();
    RdVal st = rd_struct_new(ty->struct_name ? ty->struct_name : "struct", ty->nfields);
    int64_t seen_words = (ty->nfields + 63) / 64;
    uint64_t seen_stack[4];
    uint64_t *seen = seen_stack;
    if (seen_words > 4) seen = (uint64_t *)rd_alloc(sizeof(uint64_t) * (size_t)seen_words);
    for (int64_t i = 0; i < seen_words; i++) seen[i] = 0;
    for (int64_t i = 0; i < ty->nfields; i++) {
        rd_struct_set(st, i, ty->fields[i].name, rd_void());
    }
    json_skip(j);
    if (*j->p != '}') {
        for (;;) {
            json_skip(j);
            int matched = -1;
            if (*j->p != '"') { j->err = "expected JSON string"; json_leave(j); return rd_void(); }
            const char *kstart = j->p + 1;
            const char *kp = kstart;
            int kesc = 0;
            while (*kp && *kp != '"') {
                if (*kp == '\\') {
                    kesc = 1;
                    kp++;
                    if (!*kp) break;
                }
                kp++;
            }
            if (*kp != '"') { j->err = "unterminated JSON string"; json_leave(j); return rd_void(); }
            if (!kesc) {
                int64_t klen = (int64_t)(kp - kstart);
                j->p = kp + 1;
                for (int64_t i = 0; i < ty->nfields; i++) {
                    if (ty->fields[i].name_len == klen && memcmp(kstart, ty->fields[i].name, (size_t)klen) == 0) {
                        matched = (int)i;
                        break;
                    }
                }
            } else {
                RdVal key = json_parse_str(j);
                if (j->err) { json_leave(j); return rd_void(); }
                for (int64_t i = 0; i < ty->nfields; i++) {
                    if (ty->fields[i].name_len == key.as.s.len && memcmp(key.as.s.ptr, ty->fields[i].name, (size_t)key.as.s.len) == 0) {
                        matched = (int)i;
                        break;
                    }
                }
            }
            if (!json_eat(j, ':')) { j->err = "expected `:` in JSON object"; json_leave(j); return rd_void(); }
            if (matched >= 0) {
                rd_json_path_field(j, ty->fields[matched].name, ty->fields[matched].name_len);
                RdVal fv = json_parse_typed(j, ty->fields[matched].ty);
                rd_json_path_pop(j);
                if (j->err) { json_leave(j); return rd_void(); }
                if (fv.tag == RD_NULL) { rd_json_fail_got(j, "value", "null"); json_leave(j); return rd_void(); }
                rd_struct_set(st, matched, ty->fields[matched].name, fv);
                seen[matched / 64] |= (uint64_t)1 << (matched % 64);
            } else {
                json_skip_value(j);
                if (j->err) { json_leave(j); return rd_void(); }
            }
            json_skip(j);
            if (*j->p == ',') { j->p++; continue; }
            break;
        }
    }
    if (!json_eat(j, '}')) { j->err = "expected `}` in JSON object"; json_leave(j); return rd_void(); }
    for (int64_t i = 0; i < ty->nfields; i++) {
        if ((seen[i / 64] & ((uint64_t)1 << (i % 64))) == 0) {
            rd_json_fail_missing(j, ty->fields[i].name, ty->fields[i].name_len);
            json_leave(j);
            return rd_void();
        }
    }
    json_leave(j);
    return st;
}

static RdVal json_parse_typed(JsonParser *j, JsonType *ty) {
    json_skip(j);
    if (*j->p == '"') {
        RdVal s = json_parse_str(j);
        if (j->err) return rd_void();
        if (ty->kind == JT_STR || ty->kind == JT_ANY) return s;
        rd_json_fail_got(j, ty->desc ? ty->desc : "value", "str");
        return rd_void();
    }
    if (*j->p == 't' && strncmp(j->p, "true", 4) == 0) {
        j->p += 4;
        if (ty->kind == JT_BOOL || ty->kind == JT_ANY) return rd_bool(1);
        rd_json_fail_got(j, ty->desc ? ty->desc : "value", "bool");
        return rd_void();
    }
    if (*j->p == 'f' && strncmp(j->p, "false", 5) == 0) {
        j->p += 5;
        if (ty->kind == JT_BOOL || ty->kind == JT_ANY) return rd_bool(0);
        rd_json_fail_got(j, ty->desc ? ty->desc : "value", "bool");
        return rd_void();
    }
    if (*j->p == 'n' && strncmp(j->p, "null", 4) == 0) {
        j->p += 4;
        if (ty->kind == JT_ANY) {
            RdVal v; v.tag = RD_NULL; v.as.i = 0; return v;
        }
        rd_json_fail_got(j, ty->desc ? ty->desc : "value", "null");
        return rd_void();
    }
    if (*j->p == '-' || (*j->p >= '0' && *j->p <= '9')) {
        return json_parse_number(j, ty);
    }
    if (*j->p == '[') {
        if (ty->kind != JT_LIST && ty->kind != JT_ANY) {
            rd_json_fail(j, ty->desc ? ty->desc : "array");
            return rd_void();
        }
        if (!json_enter(j)) return rd_void();
        j->p++;
        JsonType *elem = ty->kind == JT_ANY ? json_type_any() : ty->inner;
        RdVal list = rd_list_new();
        json_skip(j);
        if (*j->p == ']') { j->p++; json_leave(j); return list; }
        int64_t index = 0;
        for (;;) {
            rd_json_path_index(j, index);
            RdVal item = json_parse_typed(j, elem);
            rd_json_path_pop(j);
            if (j->err) { json_leave(j); return rd_void(); }
            rd_list_push(list, item);
            index++;
            json_skip(j);
            if (*j->p == ',') { j->p++; continue; }
            if (*j->p == ']') { j->p++; json_leave(j); return list; }
            j->err = "expected `,` or `]` in JSON array";
            json_leave(j);
            return rd_void();
        }
    }
    if (*j->p == '{') {
        if (ty->kind == JT_STRUCT) return json_parse_struct(j, ty);
        if (ty->kind != JT_MAP && ty->kind != JT_ANY) {
            rd_json_fail(j, ty->desc ? ty->desc : "object");
            return rd_void();
        }
        if (!json_enter(j)) return rd_void();
        j->p++;
        JsonType *inner = ty->kind == JT_ANY ? json_type_any() : ty->inner;
        RdVal map = rd_map_new();
        json_skip(j);
        if (*j->p != '}') {
            for (;;) {
                RdVal key = json_parse_str(j);
                if (j->err) { json_leave(j); return rd_void(); }
                if (!json_eat(j, ':')) { j->err = "expected `:` in JSON object"; json_leave(j); return rd_void(); }
                rd_json_path_field(j, key.as.s.ptr, key.as.s.len);
                RdVal val = json_parse_typed(j, inner);
                rd_json_path_pop(j);
                if (j->err) { json_leave(j); return rd_void(); }
                rd_map_set(map, key, val);
                json_skip(j);
                if (*j->p == ',') { j->p++; continue; }
                break;
            }
        }
        if (!json_eat(j, '}')) { j->err = "expected `}` in JSON object"; json_leave(j); return rd_void(); }
        json_leave(j);
        return map;
    }
    j->err = "invalid JSON";
    return rd_void();
}

RdVal rd_json_parse(RdVal s, const char *desc) {
    JsonParser j;
    rd_json_init(&j, s);
    JsonType *ty = json_compile_desc(desc ? desc : "any");
    RdVal v = json_parse_typed(&j, ty);
    json_skip(&j);
    if (!j.err && *j.p != 0) j.err = "trailing JSON input";
    if (j.err) return rd_err(rd_error(rd_str_lit(j.err, (int64_t)strlen(j.err))));
    return rd_ok(v);
}

void rd_json_init(RdJson *j, RdVal s) {
    RdStr in = rd_as_str(s);
    j->p = rd_cstr(in);
    j->err = NULL;
    j->err_buf = NULL;
    j->path[0] = 0;
    j->path_len = 0;
    j->path_depth = 0;
    j->depth = 0;
}

RdVal rd_json_finish(RdJson *j, RdVal v) {
    json_skip(j);
    if (!j->err && *j->p != 0) j->err = "trailing JSON input";
    if (j->err) return rd_err(rd_error(rd_str_lit(j->err, (int64_t)strlen(j->err))));
    return rd_ok(v);
}

void rd_json_ws(RdJson *j) { json_skip(j); }

int rd_json_take(RdJson *j, char c) { return json_eat(j, c); }

RdVal rd_json_read_str(RdJson *j) { return json_parse_str(j); }

RdVal rd_json_read_i64(RdJson *j) {
    JsonType ty = { JT_I64, NULL, NULL, 0, NULL, "i64" };
    return json_parse_typed(j, &ty);
}

RdVal rd_json_read_f64(RdJson *j) {
    JsonType ty = { JT_F64, NULL, NULL, 0, NULL, "f64" };
    return json_parse_typed(j, &ty);
}

RdVal rd_json_read_bool(RdJson *j) {
    JsonType ty = { JT_BOOL, NULL, NULL, 0, NULL, "bool" };
    return json_parse_typed(j, &ty);
}

void rd_json_skip_value(RdJson *j) { json_skip_value(j); }

int rd_json_read_key(RdJson *j, const char **name, int64_t *len) {
    json_skip(j);
    if (*j->p != '"') { j->err = "expected JSON string"; return 0; }
    const char *start = j->p + 1;
    const char *p = start;
    int escaped = 0;
    while (*p && *p != '"') {
        if (*p == '\\') {
            escaped = 1;
            p++;
            if (!*p) break;
        }
        p++;
    }
    if (*p != '"') { j->err = "unterminated JSON string"; return 0; }
    if (!escaped) {
        *name = start;
        *len = (int64_t)(p - start);
        j->p = p + 1;
        return 1;
    }
    RdVal key = json_parse_str(j);
    if (j->err) return 0;
    *name = key.as.s.ptr;
    *len = key.as.s.len;
    return 1;
}

RdVal rd_json_read_desc(RdJson *j, const char *desc) {
    JsonType *ty = json_compile_desc(desc ? desc : "any");
    return json_parse_typed(j, ty);
}

static RdVal stringify_inner(RdVal v) {
    switch (v.tag) {
        case RD_STR: {
            RdVal out = rd_str_lit("\"", 1);
            for (int64_t i = 0; i < v.as.s.len; i++) {
                char c = v.as.s.ptr[i];
                if (c == '"' || c == '\\') {
                    char buf[3] = {'\\', c, 0};
                    out = rd_concat(out, rd_str_lit(buf, 2));
                } else if (c == '\n') out = rd_concat(out, rd_str_lit("\\n", 2));
                else {
                    char buf[2] = {c, 0};
                    out = rd_concat(out, rd_str_lit(buf, 1));
                }
            }
            return rd_concat(out, rd_str_lit("\"", 1));
        }
        case RD_NULL: return rd_str_lit("null", 4);
        case RD_I64: case RD_F64: case RD_BOOL: return rd_str_of(v);
        case RD_LIST: {
            list_ensure_boxed(v.as.list);
            RdVal out = rd_str_lit("[", 1);
            for (int64_t i = 0; i < v.as.list->len; i++) {
                if (i) out = rd_concat(out, rd_str_lit(",", 1));
                out = rd_concat(out, stringify_inner(v.as.list->data[i]));
            }
            return rd_concat(out, rd_str_lit("]", 1));
        }
        case RD_MAP: {
            RdVal out = rd_str_lit("{", 1);
            for (int64_t i = 0; i < v.as.map->len; i++) {
                if (i) out = rd_concat(out, rd_str_lit(",", 1));
                RdMapEntry *e = &v.as.map->data[i];
                RdVal key = e->key_is_str ? (RdVal){.tag = RD_STR, .as.s = e->key_s} : rd_str_of(rd_i64(e->key_i));
                out = rd_concat(out, stringify_inner(e->key_is_str ? key : rd_str_of(key)));
                out = rd_concat(out, rd_str_lit(":", 1));
                out = rd_concat(out, stringify_inner(e->value));
            }
            return rd_concat(out, rd_str_lit("}", 1));
        }
        case RD_STRUCT: {
            RdVal out = rd_str_lit("{", 1);
            for (int64_t i = 0; i < v.as.st->len; i++) {
                if (i) out = rd_concat(out, rd_str_lit(",", 1));
                out = rd_concat(out, stringify_inner(rd_str_lit(v.as.st->names[i], (int64_t)strlen(v.as.st->names[i]))));
                out = rd_concat(out, rd_str_lit(":", 1));
                out = rd_concat(out, stringify_inner(v.as.st->fields[i]));
            }
            return rd_concat(out, rd_str_lit("}", 1));
        }
        default:
            return rd_str_lit("null", 4);
    }
}

RdVal rd_json_stringify(RdVal v) { return stringify_inner(v); }

static void snap_u32(FILE *f, uint32_t v) {
    unsigned char b[4] = {
        (unsigned char)(v),
        (unsigned char)(v >> 8),
        (unsigned char)(v >> 16),
        (unsigned char)(v >> 24),
    };
    fwrite(b, 1, 4, f);
}

static void snap_i64(FILE *f, int64_t v) {
    uint64_t u = (uint64_t)v;
    unsigned char b[8];
    for (int i = 0; i < 8; i++) b[i] = (unsigned char)(u >> (8 * i));
    fwrite(b, 1, 8, f);
}

static void snap_bytes(FILE *f, const char *p, int64_t n) {
    snap_u32(f, (uint32_t)n);
    if (n > 0) fwrite(p, 1, (size_t)n, f);
}

static void snap_cstr(FILE *f, const char *s) {
    snap_bytes(f, s, (int64_t)strlen(s));
}

static void snap_val(FILE *f, RdVal v);

static void snap_structish(FILE *f, RdVal v) {
    snap_cstr(f, v.as.st->type_name ? v.as.st->type_name : "");
    snap_u32(f, (uint32_t)v.as.st->len);
    for (int64_t i = 0; i < v.as.st->len; i++) {
        snap_cstr(f, v.as.st->names[i] ? v.as.st->names[i] : "");
        snap_val(f, v.as.st->fields[i]);
    }
}

static void snap_val(FILE *f, RdVal v) {
    fputc((int)v.tag, f);
    switch (v.tag) {
        case RD_VOID:
        case RD_NULL:
            break;
        case RD_I64:
        case RD_DUR:
            snap_i64(f, v.as.i);
            break;
        case RD_F64: {
            union { double d; uint64_t u; } u;
            u.d = v.as.f;
            snap_i64(f, (int64_t)u.u);
            break;
        }
        case RD_BOOL:
            fputc(v.as.b ? 1 : 0, f);
            break;
        case RD_STR:
            snap_bytes(f, v.as.s.ptr, v.as.s.len);
            break;
        case RD_LIST:
            snap_u32(f, (uint32_t)v.as.list->len);
            for (int64_t i = 0; i < v.as.list->len; i++) snap_val(f, rd_list_get(v, rd_i64(i)));
            break;
        case RD_MAP:
            snap_u32(f, (uint32_t)v.as.map->len);
            for (int64_t i = 0; i < v.as.map->len; i++) {
                RdMapEntry *e = &v.as.map->data[i];
                fputc(e->key_is_str ? 1 : 0, f);
                if (e->key_is_str) snap_bytes(f, e->key_s.ptr, e->key_s.len);
                else snap_i64(f, e->key_i);
                snap_val(f, e->value);
            }
            break;
        case RD_STRUCT:
        case RD_ENUM:
            snap_structish(f, v);
            break;
        case RD_OK:
            snap_val(f, rd_ok_value(v));
            break;
        case RD_ERR: {
            RdVal err = v;
            err.tag = RD_STRUCT;
            snap_structish(f, err);
            break;
        }
        default:
            break;
    }
}

void rd_repl_write_snapshot(const char *path, int n, const char **names, RdVal *vals) {
    FILE *f = fopen(path, "wb");
    if (!f) rd_abort("cannot write REPL snapshot");
    fwrite("RDSN", 1, 4, f);
    snap_u32(f, (uint32_t)n);
    for (int i = 0; i < n; i++) {
        snap_cstr(f, names[i]);
        snap_val(f, vals[i]);
    }
    fclose(f);
}

static void disp_escape(FILE *f, RdStr s) {
    fputc('"', f);
    for (int64_t i = 0; i < s.len; i++) {
        unsigned char c = (unsigned char)s.ptr[i];
        if (c == '"' || c == '\\') {
            fputc('\\', f);
            fputc((int)c, f);
        } else if (c == '\n') {
            fputs("\\n", f);
        } else if (c == '\t') {
            fputs("\\t", f);
        } else if (c == '\r') {
            fputs("\\r", f);
        } else {
            fputc((int)c, f);
        }
    }
    fputc('"', f);
}

static void disp_val(FILE *f, RdVal v) {
    switch (v.tag) {
        case RD_I64:
            fprintf(f, "%lld", (long long)v.as.i);
            break;
        case RD_F64:
            fprintf(f, "%.15g", v.as.f);
            break;
        case RD_BOOL:
            fputs(v.as.b ? "true" : "false", f);
            break;
        case RD_STR:
            disp_escape(f, v.as.s);
            break;
        case RD_DUR:
            fprintf(f, "%lldms", (long long)v.as.i);
            break;
        case RD_VOID:
            fputs("void", f);
            break;
        case RD_LIST:
            fputc('[', f);
            for (int64_t i = 0; i < v.as.list->len; i++) {
                if (i) fputs(", ", f);
                disp_val(f, rd_list_get(v, rd_i64(i)));
            }
            fputc(']', f);
            break;
        case RD_MAP:
            fputc('{', f);
            for (int64_t i = 0; i < v.as.map->len; i++) {
                if (i) fputs(", ", f);
                RdMapEntry *e = &v.as.map->data[i];
                if (e->key_is_str) disp_escape(f, e->key_s);
                else fprintf(f, "%lld", (long long)e->key_i);
                fputs(": ", f);
                disp_val(f, e->value);
            }
            fputc('}', f);
            break;
        case RD_STRUCT: {
            const char *tn = v.as.st->type_name ? v.as.st->type_name : "struct";
            fprintf(f, "%s { ", tn);
            for (int64_t i = 0; i < v.as.st->len; i++) {
                if (i) fputs(", ", f);
                fprintf(f, "%s: ", v.as.st->names[i]);
                disp_val(f, v.as.st->fields[i]);
            }
            fputs(" }", f);
            break;
        }
        case RD_ENUM: {
            const char *tn = v.as.st->type_name ? v.as.st->type_name : "enum";
            fputs(tn, f);
            if (v.as.st->len > 0) {
                fputc('(', f);
                for (int64_t i = 0; i < v.as.st->len; i++) {
                    if (i) fputs(", ", f);
                    fprintf(f, "%s: ", v.as.st->names[i]);
                    disp_val(f, v.as.st->fields[i]);
                }
                fputc(')', f);
            }
            break;
        }
        case RD_OK:
            fputs("Ok(value: ", f);
            disp_val(f, rd_ok_value(v));
            fputc(')', f);
            break;
        case RD_ERR: {
            RdVal err = v;
            err.tag = RD_STRUCT;
            fputs("Err(error: ", f);
            disp_val(f, err);
            fputc(')', f);
            break;
        }
        default:
            fputs("null", f);
            break;
    }
}

void rd_repl_write_display(const char *path, RdVal v) {
    FILE *f = fopen(path, "wb");
    if (!f) rd_abort("cannot write REPL result");
    disp_val(f, v);
    fclose(f);
}
