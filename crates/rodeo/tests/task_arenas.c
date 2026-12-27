/* From the repository root, with an empty scratch directory $out:
 * cc -std=c11 -pthread -Dmalloc=count_malloc -Dpthread_create=test_create \
 *    -c crates/rodeo/runtime/rodeo_rt.c -o "$out/rt.o"
 * cc -std=c11 -pthread crates/rodeo/tests/task_arenas.c "$out/rt.o" -o "$out/tasks"
 * "$out/tasks"
 * For leak and lifetime checks, add -g -fsanitize=address,undefined to both commands.
 */
#include "../runtime/rodeo_rt.h"
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>

static atomic_size_t blocks;
static _Thread_local int starts = -1;

void *count_malloc(size_t n) {
    if (n >= 1024 * 1024) atomic_fetch_add(&blocks, 1);
    return malloc(n);
}

int test_create(pthread_t *thread, const pthread_attr_t *attr,
                void *(*run)(void *), void *arg) {
    if (starts == 0) return EAGAIN;
    if (starts > 0) --starts;
    return pthread_create(thread, attr, run, arg);
}

static void expect(RdVal v, const char *s) {
    RdStr text = rd_as_str(v);
    assert((size_t)text.len == strlen(s) && !memcmp(text.ptr, s, strlen(s)));
}

static RdVal child(RdVal s) {
    if (rd_as_str(s).ptr[0] == '2') return rd_err(rd_error(s));
    RdVal list = rd_list_new_str();
    rd_list_push(list, s); /* borrowed from the parent */
    rd_list_push(list, rd_concat(s, s));
    return rd_ok(list);
}

static RdVal nested(RdVal n) {
    return rd_task_join(rd_task_spawn(child, rd_str_of(n)));
}

static atomic_bool released;

static RdVal delayed(RdVal s) {
    while (!atomic_load(&released)) rd_time_sleep(rd_dur(1));
    return rd_concat(s, s);
}

static RdVal launch(RdVal n) {
    return rd_task_spawn(delayed, rd_str_of(n));
}

static RdVal write_alias(RdVal list) {
    rd_list_push(list, rd_str_lit("kept", 4));
    return rd_i64(1); /* reference escapes even with a scalar return */
}

static RdVal map_inline(RdVal input) {
    starts = 0;
    RdVal out = rd_task_map(input, rd_str_of, rd_i64(3));
    starts = -1;
    return out;
}

int main(int argc, char **argv) {
    rd_init(argc, argv);
    RdVal alias = rd_list_new_str();
    RdVal scalar = rd_task_join(rd_task_spawn(write_alias, alias));
    assert(rd_as_i64(scalar) == 1);
    RdVal first = rd_task_join(rd_task_spawn(nested, rd_i64(7)));
    size_t warm = atomic_load(&blocks);
    assert(warm > 0);
    for (int i = 0; i < 64; ++i) {
        RdVal v = rd_task_join(rd_task_spawn(nested, rd_i64(9)));
        expect(rd_list_get(rd_ok_value(v), rd_i64(1)), "99");
    }
    /* Retaining an unreachable or never reused block per task fails here. */
    assert(atomic_load(&blocks) == warm);

    /* Keep a child and its argument alive across the parent's retirement. */
    RdVal handle = rd_task_join(rd_task_spawn(launch, rd_i64(42)));
    RdVal xs = rd_list_new_i64();
    for (int i = 1; i <= 3; ++i) rd_list_push_i64(xs, i);
    RdVal ordered = rd_task_map(xs, nested, rd_i64(3));
    RdVal fallback = rd_task_join(rd_task_spawn(map_inline, xs));
    starts = 1;
    RdVal partial = rd_task_map(xs, rd_str_of, rd_i64(3));
    starts = -1;
    atomic_store(&released, true);
    expect(rd_task_join(handle), "4242");
    for (int i = 0; i < 3; ++i) {
        const char *s = (const char *[]){"1", "2", "3"}[i];
        expect(rd_list_get(fallback, rd_i64(i)), s);
        expect(rd_list_get(partial, rd_i64(i)), s);
        RdVal v = rd_list_get(ordered, rd_i64(i));
        if (i == 1) {
            assert(v.tag == RD_ERR);
            expect(rd_struct_get(v, "msg"), s);
        } else {
            expect(rd_list_get(rd_ok_value(v), rd_i64(0)), s);
        }
    }
    expect(rd_list_get(alias, rd_i64(0)), "kept");
    expect(rd_list_get(rd_ok_value(first), rd_i64(0)), "7");
    expect(rd_list_get(rd_ok_value(first), rd_i64(1)), "77");
    return 0;
}
