/* Whole-file comparison probe. The lexer has its own diagnostic tests. */
#include "program_dump.h"

static int probe(const char *src, size_t len) {
    RdcLexed lexed;
    if (rdc_lex(src, len, &lexed) != RDC_LEX_OK) return 2;
    RdcParsedProgram parsed;
    int status = 2;
    if (!lexed.error_count && rdc_parse_program(&lexed, &parsed) == RDC_PARSE_OK) {
        status = dump_items(parsed.items);
        if (!status && parsed.errors) {
            for (RdcBlockError *e = parsed.errors; e; e = e->next) error_record(e->diagnostic);
            status = 1;
        }
        rdc_program_free(&parsed);
    }
    rdc_lex_free(&lexed);
    return status;
}

int main(void) {
    return run_probe(probe);
}
