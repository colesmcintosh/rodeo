/* Wrap one decoded binding in Fixture { value: T } so the parser and the
 * snapshot field resolver exercise the exact type declared by the test. */
#include "../literal.h"
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    static unsigned char data[65536];
    size_t len = fread(data, 1, sizeof data, stdin);
    if (getchar() != EOF || ferror(stdin)) return 2;
    RdcSnapshot s;
    const char *error = rdc_read_snapshot(data, len, &s);
    if (error) {
        fputs(error, stdout);
        return 2;
    }
    int exit_code = 2;
    RdcLexed lexed = {0};
    RdcParsedProgram program = {0};
    if (rdc_lex(argv[1], strlen(argv[1]), &lexed) != RDC_LEX_OK || lexed.error_count ||
        rdc_parse_program(&lexed, &program) != RDC_PARSE_OK || program.errors) goto done;
    for (size_t i = 0; i < s.count; i++) {
        RdcText name = s.bindings[i].name;
        if (name.len != strlen(argv[2]) || (name.len && memcmp(argv[2], name.data, name.len)))
            continue;
        RdcSnapField field = {{"value", 5}, s.bindings[i].value};
        RdcSnapVal v = {.kind = RDC_SNAP_STRUCT, .as.record = {{"", 0}, &field, 1}};
        RdcTy ty = {.kind = RDC_TY_STRUCT, .as.name = {"Fixture", 7}};
        RdcFormatted out;
        RdcLiteralStatus status = rdc_literal_of(&v, &ty, program.items, &out);
        if (status == RDC_LITERAL_OK || status == RDC_LITERAL_REJECTED) {
            fwrite(out.data, 1, out.len, stdout);
            exit_code = status == RDC_LITERAL_OK ? 0 : 1;
        }
        rdc_formatted_free(&out);
        break;
    }
done:
    rdc_program_free(&program);
    rdc_lex_free(&lexed);
    rdc_snapshot_free(&s);
    return exit_code;
}
