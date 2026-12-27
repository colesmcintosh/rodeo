/* Compare parser behavior even for partially lexed input. Lexical errors
 * remain separate from syntax errors, as in the Rust parse_repl API. */
#include "../repl_parse.h"
#include "program_dump.h"

static int probe(const char *src, size_t len) {
    RdcLexed lexed;
    if (rdc_lex(src, len, &lexed) != RDC_LEX_OK) return 2;
    RdcParsedRepl parsed;
    int status = 2;
    if (rdc_parse_repl(&lexed, &parsed) == RDC_PARSE_OK) {
        printf("%d %zu ", rdc_repl_needs_more(src, len), lexed.error_count);
        switch (parsed.kind) {
            case RDC_REPL_EMPTY:
                puts("Empty");
                status = 0;
                break;
            case RDC_REPL_ITEM:
                puts("Item");
                status = dump_items(parsed.as.item);
                break;
            case RDC_REPL_STMT:
                puts("Stmt");
                status = dump_stmt(parsed.as.stmt);
                break;
        }
        if (!status && (lexed.error_count || parsed.errors)) {
            for (RdcBlockError *e = parsed.errors; e; e = e->next) error_record(e->diagnostic);
            status = 1;
        }
        rdc_repl_free(&parsed);
    }
    rdc_lex_free(&lexed);
    return status;
}

int main(void) {
    return run_probe(probe);
}
