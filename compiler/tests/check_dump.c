/* Whole-program semantic oracle. Exit 0 for success, 1 for diagnostics,
 * 2 for syntax, unsupported inputs, or probe failures. */
#include "../check.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool json(RdcText file, const RdcDiagnostic *items, size_t count) {
    RdcRendered out;
    if (rdc_render_json(file, items, count, &out) != RDC_DIAG_OK) return false;
    bool ok = fwrite(out.data, 1, out.len, stdout) == out.len;
    free(out.data);
    return ok;
}

static bool dump(RdcText file, RdcDiagnostics diagnostics) {
    if (!json(file, diagnostics.items, diagnostics.count)) return false;
    /* CLI JSON deduplicates and omits scalar offsets. Also preserve the
     * original stream, rendering one diagnostic at a time. */
    for (size_t i = 0; i < diagnostics.count; ++i) {
        const RdcDiagnostic *d = &diagnostics.items[i];
        if (printf("%zu %zu\n", d->span.start.offset, d->span.end.offset) < 0 ||
            !json(file, d, 1)) return false;
    }
    return fflush(stdout) == 0;
}

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    RdcChecker checker = {.file = {argv[1], strlen(argv[1])}};
    RdcLexed lexed = {0};
    RdcParsedProgram parsed = {0};
    int status = 2;
    if (rdc_lex(argv[2], strlen(argv[2]), &lexed) == RDC_LEX_OK && !lexed.error_count &&
        rdc_parse_program(&lexed, &parsed) == RDC_PARSE_OK && !parsed.errors &&
        rdc_check_program(&checker, &parsed, false) == RDC_CHECK_OK &&
        dump(checker.file, checker.diagnostics)) {
        status = checker.diagnostics.count ? 1 : 0;
    }
    rdc_checker_free(&checker);
    rdc_program_free(&parsed);
    rdc_lex_free(&lexed);
    return status;
}
