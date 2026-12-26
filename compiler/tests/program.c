#include "../program.h"

#include <assert.h>
#include <string.h>

static RdcLexed lexed;
static RdcParsedProgram parsed;

static void clear(void) {
    rdc_program_free(&parsed);
    assert(!parsed.items && !parsed.errors && !parsed.storage);
    rdc_lex_free(&lexed);
}

static void same(RdcText text, const char *expected) {
    assert(text.len == strlen(expected));
    assert(!memcmp(text.data, expected, text.len));
}

static RdcItem *parse(const char *src, const char *codes) {
    clear();
    assert(rdc_lex(src, strlen(src), &lexed) == RDC_LEX_OK && !lexed.error_count);
    assert(rdc_parse_program(&lexed, &parsed) == RDC_PARSE_OK);
    for (const RdcBlockError *e = parsed.errors; e; e = e->next) {
        assert(e->diagnostic.code.len == 5);
        assert(!strncmp(e->diagnostic.code.data, codes, 5));
        codes += 5;
    }
    assert(!*codes);
    return parsed.items;
}

static void declarations(void) {
    assert(!parse("", ""));
    assert(!parse("// nothing here\n\n", ""));
    RdcItem *s = parse("// 🐴\r\nstruct Row { key: str values: [!lib.Val<T>], }\n"
                       "enum Shape { Point Rect(\nw: i64, h: i64,\n), Empty(), }\n"
                       "fn area(s: Shape,\ncounts: {str: i64},) -> !i64 {\n"
                       "match s { Point => return 0, Rect(w: i64, h: i64) => return w * h }\n"
                       "}", "");
    assert(s && s->kind == RDC_ITEM_STRUCT);
    RdcSpan span = rdc_range_span(s->range);
    assert(span.start.offset == 6 && span.start.line == 2 && span.start.column == 1);
    same(s->name->as.text, "Row");
    RdcField *f = s->as.fields;
    same(f->name->as.text, "key");
    assert(f->name->span.end.offset - f->name->span.start.offset == 3);
    assert(!f->next->next && f->next->type->kind == RDC_TYPE_LIST);
    RdcType *value = f->next->type->children;
    assert(value->kind == RDC_TYPE_RESULT && value->children->member);
    same(value->children->member->as.text, "Val");
    assert(value->children->children->kind == RDC_TYPE_NAMED);

    RdcItem *e = s->next;
    assert(e->kind == RDC_ITEM_ENUM);
    RdcVariant *v = e->as.variants;
    assert(!v->payload && !v->next->next->payload && !v->next->next->next);
    same(v->next->name->as.text, "Rect");
    same(v->next->payload->next->name->as.text, "h");
    assert(!v->next->payload->next->next);

    RdcItem *fn = e->next;
    assert(fn->kind == RDC_ITEM_FN && !fn->next);
    assert(fn->as.function.params->next->type->kind == RDC_TYPE_MAP);
    assert(fn->as.function.ret->kind == RDC_TYPE_RESULT);
    assert(fn->as.function.body->statements->kind == RDC_STMT_MATCH);
    assert(fn->range.last == fn->as.function.body->range.last);
    assert(fn->range.last + 1 == lexed.tokens + lexed.token_count - 1);
}

static void recovery(void) {
    RdcItem *fn = parse("let z = 0\nstruct Bad { key i64 } fn kept() -> void {let n = 1\nreturn}\n"
                        "enum X { A(x: T y: T) } fn lost() -> struct Row {}",
                        "E0101E0106E0134E0114E0126");
    assert(fn->kind == RDC_ITEM_FN && fn->as.function.body->statements->kind == RDC_STMT_RETURN);
    same(fn->name->as.text, "kept");
    assert(fn->next->kind == RDC_ITEM_STRUCT && !fn->next->as.fields && !fn->next->next);
    same(parsed.errors->next->next->diagnostic.message, "missing type on `n`");
    assert(parsed.errors->next->next->diagnostic.span.start.line == 2);
    RdcItem *e = parse("fn a -> T {} fn b() T {} enum Good {}", "E0118E0122");
    assert(e->kind == RDC_ITEM_ENUM && !e->as.variants && !e->next);
    same(parsed.errors->diagnostic.fix, "insert `(`");
    same(parsed.errors->next->diagnostic.fix, "insert `->`");
    assert(!parse("struct enum fn", "E0103E0109E0117"));
    assert(!parse("struct S { x: T", "E0107"));
    assert(!parse("enum E { X(a: T)", "E0115"));
    assert(!parse("fn f() -> T { let x = 1", "E0134E0132"));
}

static void many_items(void) {
    const char row[] = "struct Row { a: i64 } enum E { A(x: T) } fn f() -> T { return x }\n";
    enum { COUNT = 512 };
    static char file[(sizeof row - 1) * COUNT + 1];
    for (size_t i = 0; i < COUNT; i++) memcpy(file + i * (sizeof row - 1), row, sizeof row);
    RdcItem *item = parse(file, "");
    for (size_t i = 0; i < COUNT; i++) {
        assert(item->kind == RDC_ITEM_STRUCT && item->next->kind == RDC_ITEM_ENUM);
        item = item->next->next;
        assert(item->kind == RDC_ITEM_FN && item->as.function.body->statements);
        item = item->next;
    }
    assert(!item);
}

static void nesting(void) {
    char deep[257], file[1024];
    memset(deep, '!', 256);
    deep[256] = '\0';
    strcpy(file, "fn f() -> ");
    strcat(file, deep + 1);
    strcat(file, "T {}");
    assert(parse(file, "")->kind == RDC_ITEM_FN);
    strcpy(file, "fn f() -> ");
    strcat(file, deep);
    strcat(file, "T {} fn g() -> ");
    strcat(file, deep + 1);
    strcat(file, "T {} fn kept() -> void {}");
    RdcItem *item = parse(file, "E0166E0166");
    same(item->name->as.text, "kept");
    assert(!item->next);
    clear();
}

int main(void) {
    assert(rdc_parse_program(&lexed, &parsed) == RDC_PARSE_INVALID_TOKENS);
    declarations();
    recovery();
    many_items();
    nesting();
    const char src[] = "@ fn f() -> void {}";
    assert(rdc_lex(src, sizeof src - 1, &lexed) == RDC_LEX_OK && lexed.error_count);
    assert(rdc_parse_program(&lexed, &parsed) == RDC_PARSE_OK && parsed.items);
    assert(!parsed.errors && lexed.error_count);
    rdc_program_free(&parsed);
    lexed.token_count--;
    assert(rdc_parse_program(&lexed, &parsed) == RDC_PARSE_INVALID_TOKENS);
    lexed.token_count++;
    clear();
}
