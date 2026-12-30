#include "../runtime/rodeo_rt.h"

#include <assert.h>
#include <unistd.h>

static RdVal walk(const char *path, int64_t count) {
    RdVal r = rd_fs_walk(rd_str_lit(path, (int64_t)strlen(path)));
    assert(r.tag == RD_OK && r.as.ok->tag == RD_LIST);
    assert(r.as.ok->as.list->len == count);
    return *r.as.ok;
}

static void entry(RdVal list, int64_t index, const char *path, int64_t file_size) {
    RdVal e = rd_list_get(list, rd_i64(index));
    assert(e.tag == RD_STRUCT && !strcmp(e.as.st->type_name, "fs.Entry"));
    RdStr p = rd_as_str(rd_struct_get(e, "path"));
    assert(p.len == (int64_t)strlen(path) && !memcmp(p.ptr, path, (size_t)p.len));
    assert(rd_struct_get(e, "is_file").as.b == (file_size >= 0));
    assert(rd_struct_get(e, "is_dir").as.b == (file_size < 0));
    if (file_size >= 0) assert(rd_as_i64(rd_struct_get(e, "size")) == file_size);
}

static void symlink_entry(RdVal list, int64_t index, const char *path) {
    RdVal e = rd_list_get(list, rd_i64(index));
    assert(e.tag == RD_STRUCT && !strcmp(e.as.st->type_name, "fs.Entry"));
    RdStr p = rd_as_str(rd_struct_get(e, "path"));
    assert(p.len == (int64_t)strlen(path) && !memcmp(p.ptr, path, (size_t)p.len));
    assert(!rd_struct_get(e, "is_file").as.b);
    assert(!rd_struct_get(e, "is_dir").as.b);
}

int main(int argc, char **argv) {
    assert(argc == 2 && chdir(argv[1]) == 0);
    rd_init(argc, argv);
    RdVal list = walk("./tree", 5), alias = list;
    /* A path prefix sorts first, then '.' before '/' across subtrees. */
    entry(list, 0, "./tree", -1);
    entry(list, 1, "./tree/a", -1);
    entry(list, 2, "./tree/a.txt", 1);
    entry(list, 3, "./tree/a/z", 3);
    entry(list, 4, "./tree/empty", -1);
    entry(walk("tree/empty", 1), 0, "tree/empty", -1);
    entry(walk("tree/a.txt", 1), 0, "tree/a.txt", 1);
    entry(walk("link", 2), 1, "link/z", 3);
    /* Nested directory symlinks are listed but not followed, including loops. */
    RdVal loops = walk("loops", 5);
    entry(loops, 0, "loops", -1);
    symlink_entry(loops, 1, "loops/linkdir");
    entry(loops, 2, "loops/real", -1);
    entry(loops, 3, "loops/real/f.txt", 3);
    symlink_entry(loops, 4, "loops/real/loop");
    RdVal missing = rd_fs_walk(rd_str_static("missing", 7));
    assert(missing.tag == RD_ERR);
    RdStr msg = rd_as_str(rd_struct_get(missing, "msg"));
    const char prefix[] = "cannot walk `missing`: ";
    assert(msg.len >= (int64_t)sizeof prefix && !memcmp(msg.ptr, prefix, sizeof prefix - 1));

    /* Entries survive further walks and growth of the returned boxed list. */
    RdVal file = rd_list_get(alias, rd_i64(3));
    for (int i = 0; i < 16; ++i) rd_list_push(list, file);
    entry(alias, 20, "./tree/a/z", 3);
    rd_list_set(alias, rd_i64(1), file);
    entry(list, 1, "./tree/a/z", 3);
    return 0;
}
