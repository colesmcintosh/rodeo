/* Each branch in the parity fixture starts with let ... = json.parse<T>(...)? */
#include "../json_codegen.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    assert(argc == 2);
    RdcLexed lexed;
    RdcParsedProgram program;
    assert(rdc_lex(argv[1], strlen(argv[1]), &lexed) == RDC_LEX_OK && !lexed.error_count);
    assert(rdc_parse_program(&lexed, &program) == RDC_PARSE_OK && !program.errors);
    const RdcItem *fn = program.items;
    assert(fn);
    while (fn->next) fn = fn->next;
    assert(fn->kind == RDC_ITEM_FN);
    RdcJsonCodegen *g = rdc_json_codegen_new(program.items);
    assert(g);
    const char *separator = "";
    for (const RdcStmt *s = fn->as.function.body->statements; s; s = s->next) {
        if (s->kind != RDC_STMT_IF) continue;
        const RdcStmt *binding = s->as.control.body->statements;
        assert(binding && binding->kind == RDC_STMT_LET);
        const RdcExpr *value = binding->as.binding.value;
        assert(value && value->kind == RDC_EXPR_TRY);
        const RdcExpr *call = value->as.inner;
        assert(call->kind == RDC_EXPR_CALL && call->as.sequence.types);
        RdcJsonParser parser;
        assert(rdc_json_codegen_request(g, call->as.sequence.types, &parser) == RDC_JSON_OK);
        printf("%s%s", separator, parser.name);
        separator = " ";
    }
    RdcText protos = rdc_json_prototypes(g), defs = rdc_json_definitions(g);
    assert(protos.len && defs.len);
    printf("\n%zu\n", protos.len);
    fwrite(protos.data, 1, protos.len, stdout);
    fwrite(defs.data, 1, defs.len, stdout);
    rdc_json_codegen_free(g);
    rdc_program_free(&program);
    rdc_lex_free(&lexed);
    return fflush(stdout) || ferror(stdout);
}
