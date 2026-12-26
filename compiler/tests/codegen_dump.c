/* Default: wrap each expression in print(str(...)) in a fixed function.
 * --calls: emit the expression statements themselves for a test harness. */
#include "../codegen.h"

#include <stdio.h>
#include <string.h>

static bool fixture_function(const void *context, RdcText name, size_t arity) {
    (void)context;
    static const struct { const char *name; size_t arity; } functions[] = {
        {"pair", 2}, {"hello", 0}, {"tap", 1}, {"show_i64", 1}, {"show_f64", 1}
    };
    for (size_t i = 0; i < sizeof functions / sizeof functions[0]; ++i) {
        if (functions[i].arity == arity && strlen(functions[i].name) == name.len &&
            !memcmp(functions[i].name, name.data, name.len)) return true;
    }
    return false;
}

static int expression(RdcEmitter *g, const char *src, bool calls) {
    RdcLexed lexed;
    if (rdc_lex(src, strlen(src), &lexed) != RDC_LEX_OK) return 2;
    RdcParsedExpr parsed;
    int result = 2;
    if (!lexed.error_count && rdc_parse_expression(&lexed, &parsed) == RDC_PARSE_OK) {
        RdcCode value = {0};
        if (parsed.root && !parsed.error.code.data) {
            RdcEmitStatus status = rdc_emit_boxed(g, parsed.root, &value);
            if (status == RDC_EMIT_UNSUPPORTED) result = 1;
            if (status == RDC_EMIT_OK) {
                RdcCode *s = &g->statements;
                if (s->len) fwrite(s->data, 1, s->len, stdout);
                fputs(calls ? "    (void)" : "    (void)rd_print(rd_str_of(", stdout);
                fwrite(value.data, 1, value.len, stdout);
                fputs(calls ? ";\n" : "));\n", stdout);
                rdc_code_free(s);
                result = 0;
            }
        }
        rdc_code_free(&value);
        rdc_expr_free(&parsed);
    }
    rdc_lex_free(&lexed);
    return result;
}

int main(int argc, char **argv) {
    RdcEmitter g = {0};
    bool calls = argc > 1 && !strcmp(argv[1], "--calls");
    if (calls) {
        g.is_boxed_fn = fixture_function;
    } else {
        fputs("#include \"rodeo_rt.h\"\n\n"
              "RdVal rd_fn_main(void);\n\n"
              "RdVal rd_fn_main(void) {\n"
              "    RdVal x = rd_i64(7);\n"
              "    RdVal y = rd_i64(2);\n"
              "    RdVal z = rd_i64(0);\n", stdout);
    }
    int status = 0;
    for (int i = calls ? 2 : 1; i < argc && !status; ++i) status = expression(&g, argv[i], calls);
    rdc_code_free(&g.statements);
    if (status) return status;
    if (!calls) {
        fputs("\n    return rd_ok(rd_void());\n"
              "}\n\n"
              "int main(int argc, char **argv) {\n"
              "    rd_init(argc, argv);\n"
              "    return rd_main_status(rd_fn_main());\n"
              "}\n", stdout);
    }
    return fflush(stdout) || ferror(stdout) ? 2 : 0;
}
