/* Use the production runtime's writer without invoking the compiler. */
#include "../../crates/rodeo/runtime/rodeo_rt.h"

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    rd_init(argc, argv);
    RdVal list = rd_list_new();
    rd_list_push(list, rd_void());
    rd_list_push(list, (RdVal){.tag = RD_NULL});
    rd_list_push(list, rd_bool(1));
    rd_list_push(list, rd_f64(-0.0));
    rd_list_push(list, rd_dur(-1500));
    RdVal map = rd_map_new();
    rd_map_set(map, rd_i64(INT64_MIN), rd_str_lit("a\0b", 3));
    rd_map_set(map, rd_str_lit("🐴", 4), rd_i64(INT64_MAX));
    RdVal row = rd_struct_new("Row", 2);
    rd_struct_set(row, 0, "list", list);
    rd_struct_set(row, 1, "map", map);
    const char *names[] = {"row", "result", "error"};
    RdVal vals[] = {row, rd_ok(rd_enum_new("Some", 1, rd_f64(1.5))),
                    rd_err(rd_error(rd_str_lit("bad", 3)))};
    rd_repl_write_snapshot(argv[1], 3, names, vals);
}
