#include "../syntax.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

#define TEXT(s) ((RdcText){(s), sizeof(s) - 1})

static void equal(RdcText actual, RdcText expected) {
    assert(actual.len == expected.len && !memcmp(actual.data, expected.data, actual.len));
}

static void empty(const RdcSyntax *syntax) {
    assert(!syntax->file.data && !syntax->source.data && !syntax->lexed.tokens);
    assert(!syntax->program.storage && !syntax->program.items && !syntax->program.errors);
    assert(!syntax->diagnostics.items && !syntax->diagnostics.count);
}

int main(void) {
    RdcSyntax syntax;
    RdcText file = TEXT("test 🐴.rodeo");
    RdcText src = TEXT("fn unknown()->T{return undefined(1)}");
    assert(rdc_parse_syntax(file, src, &syntax) == RDC_SYNTAX_OK);
    assert(syntax.program.items && syntax.program.items->kind == RDC_ITEM_FN);
    equal(syntax.program.items->name->as.text, TEXT("unknown"));
    assert(syntax.source.data == src.data && syntax.file.data == file.data);
    assert(!syntax.diagnostics.count && !syntax.diagnostics.items);
    rdc_syntax_free(&syntax);
    empty(&syntax);

    src = TEXT("fn f() -> void {let n = 1\nq(@)\n\n}\nstruct S { a T }\n\0\nstruct Good {}");
    assert(rdc_parse_syntax(file, src, &syntax) == RDC_SYNTAX_OK);
    assert(syntax.lexed.error_count == 2 && syntax.diagnostics.count == 4);
    RdcDiagnostic *d = syntax.diagnostics.items;
    for (size_t i = 0; i < syntax.diagnostics.count; ++i) {
        equal(d[i].file, file);
        assert(!d[i].expected.data && !d[i].actual.data && d[i].fix.len);
    }
    equal(d[0].code, TEXT("E0001"));
    assert(d[0].span.start.line == 2 && d[0].span.start.column == 3);
    equal(d[1].message, TEXT("unexpected character `\0`"));
    equal(d[2].code, TEXT("E0134"));
    equal(d[2].message, TEXT("missing type on `n`"));
    assert(d[2].span.start.line == 1 && d[2].span.start.column == 23);
    equal(d[3].code, TEXT("E0106"));
    assert(d[3].span.start.line == 5 && d[3].span.start.column == 14);
    assert(syntax.program.items);
    const RdcItem *item = syntax.program.items;
    while (item->next) item = item->next;
    equal(item->name->as.text, TEXT("Good"));
    RdcRendered json;
    assert(rdc_render_json(file, d, syntax.diagnostics.count, &json) == RDC_DIAG_OK);
    rdc_syntax_free(&syntax);
    assert(strstr(json.data, "\\u0000"));
    free(json.data);

    assert(rdc_parse_syntax(file, (RdcText){0}, &syntax) == RDC_SYNTAX_OK);
    assert(!syntax.program.items && !syntax.diagnostics.count && syntax.lexed.token_count == 1);
    rdc_syntax_free(&syntax);
    assert(rdc_parse_syntax(file, TEXT("\xc0\x80"), &syntax) == RDC_SYNTAX_INVALID_UTF8);
    empty(&syntax);
    assert(rdc_parse_syntax(file, (RdcText){NULL, 1}, &syntax) == RDC_SYNTAX_INVALID_ARGUMENT);
    empty(&syntax);
    assert(rdc_parse_syntax(file, (RdcText){"", SIZE_MAX}, &syntax) == RDC_SYNTAX_NO_MEMORY);
    empty(&syntax);
    rdc_syntax_free(&syntax);
}
