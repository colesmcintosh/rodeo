/* Only run in a fresh private directory. No installed runtime paths. */
#include "runtime_source.h"
#include "../driver.h"

#include <stdio.h>
#include <stdlib.h>

static void extract(const char *path, RdcRuntimeBytes bytes) {
    FILE *file = fopen(path, "wbx");
    if (!file) {
        perror(path);
        exit(1);
    }
    size_t written = fwrite(bytes.data, 1, bytes.len, file);
    if (fclose(file) || written != bytes.len) {
        fprintf(stderr, "Cannot extract %s\n", path);
        exit(1);
    }
}

static void build(const char *output, const char *source) {
    RdcDriverResult result = rdc_compile_c(source, ".", output);
    if (result.status != RDC_DRIVER_OK) {
        fprintf(stderr, "%s failed at stage %d (detail %d)\n",
                output, (int)result.status, result.detail);
        exit(1);
    }
}

int main(void) {
    extract("rodeo_rt.c", rdc_runtime_source.runtime_c);
    extract("rodeo_rt.h", rdc_runtime_source.runtime_h);
    if (getenv("RDC_EXTRACT_ONLY")) return 0;
    build("hello",
          "#include \"rodeo_rt.h\"\n"
          "int main(int argc, char **argv) {\n"
          "    rd_init(argc, argv);\n"
          "    rd_print(rd_str_static(\"hello\", 5));\n"
          "    return rd_main_status(rd_ok(rd_void()));\n"
          "}\n");
    build("failure",
          "#include \"rodeo_rt.h\"\n"
          "int main(int argc, char **argv) {\n"
          "    rd_init(argc, argv);\n"
          "    return rd_main_status(rd_err(rd_error(rd_str_static(\"bad\", 3))));\n"
          "}\n");
    if (getenv("RDC_TEST_HTTP")) {
        build("http",
              "#include \"rodeo_rt.h\"\n"
              "int main(int argc, char **argv) {\n"
              "    rd_init(argc, argv);\n"
              "    if (argc == 1) return rd_http_get(rd_str_static(\"\", 0)).tag != RD_ERR;\n"
              "    RdVal r = rd_http_get(rd_str_lit(argv[1], (int64_t)strlen(argv[1])));\n"
              "    if (r.tag == RD_ERR) return rd_main_status(r);\n"
              "    rd_print(rd_struct_get(rd_ok_value(r), \"body\"));\n"
              "    return 0;\n"
              "}\n");
    }
}
