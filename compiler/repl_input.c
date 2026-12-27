#include "repl_input.h"

#include <stdlib.h>
#include <string.h>

#define TEXT(s) ((RdcText){s, sizeof(s) - 1})
static const RdcText file = {"<saddle>", 8};

void rdc_repl_input_free(RdcReplInput *input) {
    if (!input) return;
    free(input->diagnostics.items);
    rdc_repl_free(&input->parsed);
    rdc_lex_free(&input->lexed);
    free(input->source);
    *input = (RdcReplInput){0};
}

static RdcInputStatus collect(RdcReplInput *input) {
    /* Session::check_input stops at the first phase with diagnostics. */
    size_t count = input->lexed.error_count;
    for (const RdcBlockError *e = input->parsed.errors; e; e = e->next) {
        if (count == SIZE_MAX) return RDC_INPUT_NO_MEMORY;
        count++;
    }
    if (count > SIZE_MAX / sizeof(RdcDiagnostic)) return RDC_INPUT_NO_MEMORY;
    RdcDiagnostic *items = malloc(count * sizeof *items);
    if (!items) return RDC_INPUT_NO_MEMORY;
    input->kind = RDC_INPUT_STMT;
    input->diagnostics = (RdcDiagnostics){items, count};
    size_t i = 0;
    for (; i < input->lexed.error_count; i++) {
        const RdcLexError *e = &input->lexed.errors[i];
        items[i] = (RdcDiagnostic){
            .file = file, .span = e->span, .code = {e->code, strlen(e->code)},
            .message = {e->message, e->message_len}, .fix = {e->fix, strlen(e->fix)}
        };
    }
    for (const RdcBlockError *e = input->parsed.errors; e; e = e->next) {
        const RdcExprError *d = &e->diagnostic;
        items[i++] = (RdcDiagnostic){
            .file = file, .span = d->span, .code = d->code,
            .message = d->message, .fix = d->fix
        };
    }
    return RDC_INPUT_OK;
}

static RdcInputStatus classify(RdcReplInput *input) {
    RdcDiagnostic error = {.file = file};
    if (input->parsed.kind == RDC_REPL_EMPTY) return RDC_INPUT_OK;
    if (input->parsed.kind == RDC_REPL_ITEM) {
        input->kind = RDC_INPUT_ITEM;
        const RdcItem *item = input->parsed.as.item;
        RdcText name = item->name->as.text;
        if (item->kind != RDC_ITEM_FN || name.len != 4 || memcmp(name.data, "main", 4))
            return RDC_INPUT_OK;
        error.code = TEXT("E0501");
        error.span = rdc_range_span(item->range);
        error.message = TEXT("the REPL already runs a session `main`");
        error.fix = TEXT("enter statements and expressions directly; define helpers with another name");
    } else {
        const RdcStmt *stmt = input->parsed.as.stmt;
        input->kind = stmt->kind == RDC_STMT_EXPR ? RDC_INPUT_EXPR : RDC_INPUT_STMT;
        switch (stmt->kind) {
            case RDC_STMT_RETURN:
                error.message = TEXT("`return` is not valid at the REPL top level");
                break;
            case RDC_STMT_BREAK:
                error.message = TEXT("`break` is not valid at the REPL top level");
                break;
            case RDC_STMT_CONTINUE:
                error.message = TEXT("`continue` is not valid at the REPL top level");
                break;
            default: return RDC_INPUT_OK;
        }
        error.code = TEXT("E0502");
        error.span = rdc_range_span(stmt->range);
        error.fix = TEXT("use `return`, `break`, and `continue` inside a function or loop");
    }
    input->diagnostics.items = malloc(sizeof error);
    if (!input->diagnostics.items) return RDC_INPUT_NO_MEMORY;
    input->diagnostics.items[0] = error;
    input->diagnostics.count = 1;
    return RDC_INPUT_OK;
}

static RdcInputStatus prepare(RdcReplInput *input) {
    if (rdc_repl_blank(input->source, input->len)) return RDC_INPUT_OK;
    RdcLexStatus lex = rdc_lex(input->source, input->len, &input->lexed);
    if (lex == RDC_LEX_INVALID_UTF8) return RDC_INPUT_INVALID_UTF8;
    if (lex != RDC_LEX_OK) return RDC_INPUT_NO_MEMORY;
    if (input->lexed.error_count) return collect(input);

    RdcParseStatus parse = rdc_parse_repl(&input->lexed, &input->parsed);
    if (parse == RDC_PARSE_NO_MEMORY) return RDC_INPUT_NO_MEMORY;
    if (parse != RDC_PARSE_OK) return RDC_INPUT_INVALID_ARGUMENT;
    if (input->parsed.errors) return collect(input);
    return classify(input);
}

RdcInputStatus rdc_repl_input(const char *source, size_t len, RdcReplInput *out) {
    if (!out) return RDC_INPUT_INVALID_ARGUMENT;
    *out = (RdcReplInput){0};
    if (!source && len) return RDC_INPUT_INVALID_ARGUMENT;
    if (len == SIZE_MAX) return RDC_INPUT_NO_MEMORY;
    out->source = malloc(len + 1);
    if (!out->source) return RDC_INPUT_NO_MEMORY;
    if (len) memcpy(out->source, source, len);
    out->source[len] = '\0';
    out->len = len;
    RdcInputStatus status = prepare(out);
    if (status != RDC_INPUT_OK) rdc_repl_input_free(out);
    return status;
}
