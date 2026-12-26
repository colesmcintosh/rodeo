#include "../repl_input.h"

#include <stdio.h>
#include <stdlib.h>

int main(void) {
    static char source[65536];
    size_t len = fread(source, 1, sizeof source, stdin);
    if (getchar() != EOF || ferror(stdin)) return 2;

    RdcReplInput input;
    if (rdc_repl_input(source, len, &input) != RDC_INPUT_OK) return 2;
    static const char *const kinds[] = {"Empty", "Item", "Stmt", "Expr"};
    RdcRendered json;
    RdcDiagStatus status = rdc_render_json((RdcText){"<saddle>", 8}, input.diagnostics.items,
                                          input.diagnostics.count, &json);
    const char *kind = kinds[input.kind];
    int code = input.diagnostics.count ? 1 : 0;
    rdc_repl_input_free(&input);
    if (status != RDC_DIAG_OK) return 2;
    puts(kind);
    fwrite(json.data, 1, json.len, stdout);
    free(json.data);
    return ferror(stdout) ? 2 : code;
}
