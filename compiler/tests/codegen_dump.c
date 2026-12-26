/* Wrap each argument in a print statement inside a fixed boxed test function.
 * Compare the entire translation unit against the Rust emitter. */
#include "../codegen.h"

#include <stdio.h>
#include <string.h>

static int expression(RdcEmitter *g, const char *src) {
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
                fputs("    (void)rd_print(rd_str_of(", stdout);
                fwrite(value.data, 1, value.len, stdout);
                fputs("));\n", stdout);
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
    fputs("#include \"rodeo_rt.h\"\n\n"
          "RdVal rd_fn_main(void);\n\n"
          "RdVal rd_fn_main(void) {\n"
          "    RdVal x = rd_i64(7);\n"
          "    RdVal y = rd_i64(2);\n"
          "    RdVal z = rd_i64(0);\n", stdout);
    int status = 0;
    for (int i = 1; i < argc && !status; ++i) status = expression(&g, argv[i]);
    rdc_code_free(&g.statements);
    if (status) return status;
    fputs("\n    return rd_ok(rd_void());\n"
          "}\n\n"
          "int main(int argc, char **argv) {\n"
          "    rd_init(argc, argv);\n"
          "    return rd_main_status(rd_fn_main());\n"
          "}\n", stdout);
    return fflush(stdout) || ferror(stdout) ? 2 : 0;
}
