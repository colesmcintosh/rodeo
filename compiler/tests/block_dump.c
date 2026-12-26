#include "block_dump.h"

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    RdcLexed lexed;
    if (rdc_lex(argv[1], strlen(argv[1]), &lexed) != RDC_LEX_OK) return 2;
    RdcParsedBlock parsed;
    int status = 2;
    if (!lexed.error_count && rdc_parse_block(&lexed, &parsed) == RDC_PARSE_OK) {
        status = parsed.root ? dump_block(parsed.root) : 0;
        if (!status && parsed.errors) {
            for (RdcBlockError *e = parsed.errors; e; e = e->next) error_record(e->diagnostic);
            status = 1;
        }
        rdc_block_free(&parsed);
    }
    rdc_lex_free(&lexed);
    return fflush(stdout) || ferror(stdout) ? 2 : status;
}
