#include "../fmt.h"

#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static void equal(RdcFormatted text, const char *expected, size_t len) {
    assert(text.data && text.len == len && text.data[len] == '\0');
    assert(!memcmp(text.data, expected, len));
}

static void check(const char *src, size_t n, const char *want, size_t len) {
    RdcFormatted first, second;
    assert(rdc_format_source(src, n, &first) == RDC_FMT_OK);
    equal(first, want, len);
    assert(rdc_format_source(first.data, first.len, &second) == RDC_FMT_OK);
    equal(second, want, len);
    rdc_formatted_free(&first);
    rdc_formatted_free(&second);
    assert(!first.data && !first.len);
}

#define CHECK(src, want) check(src, sizeof(src) - 1, want, sizeof(want) - 1)

static void programs(void) {
    CHECK("", "\n");
    CHECK("// 🐴\r\n  ", "\n");
    CHECK("struct S{}enum E{}fn f()->void{}", "struct S {}\n\nenum E {}\n\nfn f() -> void {\n}\n");
    CHECK("struct Row{x:i64 y:!mod.Box<[{str:U}],>}\n"
          "enum Shape{ None() Rect(w:f64,h:f64,), Unit }\n"
          "fn area(s:Shape,items:[i64],)->!T{\n"
          "if ok {print(\"ok\")}else if next{ return 0 }else{f()}\n"
          "for i:i64 in 0..items.len() where i>0{\n"
          "while more {break\ncontinue}\nitems[i]=items[i]+1\n}\n"
          "match s{\nNone()=>return 0,\nRect(w:f64,h:f64)=> x=w*h,\n"
          "true =>f(),\nfalse=>{return},\n_=>{}\n}\n}",
          "struct Row { x: i64, y: !mod.Box<[{str: U}]> }\n\n"
          "enum Shape { None, Rect(w: f64, h: f64), Unit }\n\n"
          "fn area(s: Shape, items: [i64]) -> !T {\n"
          "    if ok {\n        print(\"ok\")\n    } else if next {\n"
          "    return 0\n} else {\n    f()\n}\n"
          "    for i: i64 in 0..items.len() where i > 0 {\n"
          "        while more {\n            break\n            continue\n        }\n"
          "        items[i] = items[i] + 1\n    }\n"
          "    match s {\n        None => return 0\n        Rect(w: f64, h: f64) => x = w * h\n"
          "        true => f()\n        false => {\n            return\n        }\n"
          "        _ => {\n        }\n    }\n}\n");
    CHECK("fn f()->T{let x:mod.T<> =mod.T{a:[1,2,],b:{\"a\":3,},}\n"
          "var p:T=T{}\nreturn f<>(key:x.b[0]?,!(-x))}",
          "fn f() -> T {\n    let x: mod.T = mod.T { a: [1, 2], b: {\"a\": 3} }\n"
          "    var p: T = T {  }\n    return f(key: x.b[0]?, !(-x))\n}\n");
    CHECK("fn f()->void{print(\"🐴\0\\\"\\\\\\n\t\r {x} \\{ok\\}\")}",
          "fn f() -> void {\n    print(\"🐴\0\\\"\\\\\\n\\t\\r {x} \\{ok\\}\")\n}\n");
    CHECK("fn f()->T{[001,9223372036854775807,010ms,2s,3m,1h,0.00,2.5000,"
          "0.0000000000000001,1000000000000000.25,10000000000000000000000.0]}",
          "fn f() -> T {\n    [1, 9223372036854775807, 10ms, 2s, 3m, 1h, 0.0, 2.5, "
          "0.0000000000000001, 1000000000000000.3, 10000000000000000000000.0]\n}\n");
}

static void overflow(void) {
    char number[410], src[1024], expected[1024];
    memset(number, '9', 400);
    memcpy(number + 400, ".00100", 7);
    strcpy(src, "// 🐴\nfn f()->[f64]{return [00");
    strcat(src, number);
    strcat(src, ",1.500,-");
    strcat(src, number);
    strcat(src, "]}");
    strcpy(expected, "fn f() -> [f64] {\n    return [00");
    strcat(expected, number);
    strcat(expected, ", 1.5, -");
    strcat(expected, number);
    strcat(expected, "]\n}\n");
    check(src, strlen(src), expected, strlen(expected));

    RdcLexed l;
    RdcParsedExpr p;
    RdcFormatted out;
    assert(rdc_lex(number, strlen(number), &l) == RDC_LEX_OK && !l.error_count);
    assert(l.tokens[0].kind == RDC_FLOAT && isinf(l.tokens[0].as.floating));
    assert(rdc_parse_expression(&l, &p) == RDC_PARSE_OK && !p.error.code.data);
    assert(rdc_format_expr(&l, p.root, &out) == RDC_FMT_OK);
    equal(out, number, strlen(number));
    rdc_formatted_free(&out);
    l.tokens[0].as.spelling = NULL;
    assert(rdc_format_expr(&l, p.root, &out) == RDC_FMT_INVALID_AST);
    assert(!out.data && !out.len);
    rdc_expr_free(&p);
    rdc_lex_free(&l);
}

static void errors(void) {
    RdcFormatted out;
    const char *bad[] = {"@", "\xff", "let x: T = 1", "struct S { x }", "fn f() -> void {",
                         "fn f() -> T {let n = 1\nreturn n}", "fn f() -> T {return match b {}}",
                         "fn f() -> T { \"bad\\x\" }", "struct OK {} fn bad(1)"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        assert(rdc_format_source(bad[i], strlen(bad[i]), &out) == RDC_FMT_INVALID_SOURCE);
        assert(!out.data && !out.len);
    }

    const char src[] = "fn test() -> ![T] {return f(x: 3) + 1}";
    RdcLexed lexed;
    RdcParsedProgram parsed;
    assert(rdc_lex(src, sizeof src - 1, &lexed) == RDC_LEX_OK);
    assert(rdc_parse_program(&lexed, &parsed) == RDC_PARSE_OK && !parsed.errors);
    RdcType *ret = parsed.items->as.function.ret;
    RdcExpr *value = parsed.items->as.function.body->statements->as.expr;
    assert(rdc_format_type(&lexed, ret, &out) == RDC_FMT_OK);
    equal(out, "![T]", 4);
    rdc_formatted_free(&out);
    assert(rdc_format_expr(&lexed, value, &out) == RDC_FMT_OK);
    equal(out, "f(x: 3) + 1", 11);
    rdc_formatted_free(&out);

    value->as.pair.right = NULL;
    assert(rdc_format_program(&lexed, &parsed, &out) == RDC_FMT_INVALID_AST);
    assert(!out.data && !out.len);
    value->kind = RDC_EXPR_RECOVERED;
    assert(rdc_format_expr(&lexed, value, &out) == RDC_FMT_INVALID_AST);
    assert(!out.data && !out.len);
    ret->children = ret;
    assert(rdc_format_type(&lexed, ret, &out) == RDC_FMT_INVALID_AST);
    assert(!out.data && !out.len);
    rdc_program_free(&parsed);
    rdc_lex_free(&lexed);
}

static void chains(void) {
    enum { N = 20000 };
    static char buf[N * 7 + 128];
    char *p = buf;
    const char start[] = "fn f() -> T {\n    x";
    memcpy(p, start, sizeof start - 1);
    p += sizeof start - 1;
    for (int i = 0; i < N; i++) {
        memcpy(p, ".y?", 3);
        p += 3;
    }
    for (int i = 0; i < N; i++) {
        memcpy(p, " + x", 4);
        p += 4;
    }
    strcpy(p, "\n}\n");
    check(buf, strlen(buf), buf, strlen(buf));
}

int main(void) {
    programs();
    overflow();
    errors();
    chains();
}
