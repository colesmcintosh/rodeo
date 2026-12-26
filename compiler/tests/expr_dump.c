#include "ast_dump.h"

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    RdcLexed lexed;
    if (rdc_lex(argv[1], strlen(argv[1]), &lexed) != RDC_LEX_OK) return 2;
    RdcParsedExpr parsed;
    int status = 2;
    if (!lexed.error_count && rdc_parse_expression(&lexed, &parsed) == RDC_PARSE_OK) {
        status = parsed.root ? dump(parsed.root, 0) : 0;
        if (!status && parsed.error.code.data) {
            error_record(parsed.error);
            status = 1;
        }
        rdc_expr_free(&parsed);
    }
    rdc_lex_free(&lexed);
    return fflush(stdout) || ferror(stdout) ? 2 : status;
}
