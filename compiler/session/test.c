#include "session.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEXT(s) ((RdcText){s, sizeof(s) - 1})

static void same(RdcText t, const char *s) {
    assert(t.len == strlen(s) && !memcmp(t.data, s, t.len));
}

/* Own the parser and semantic type storage as a unit. */
typedef struct {
    RdcLexed lex;
    RdcParsedProgram program;
    RdcParsedBlock block;
    RdcTy types[4];
    char bytes[];
} Owner;

static size_t live;

static void release(void *p) {
    Owner *o = p;
    rdc_program_free(&o->program);
    rdc_block_free(&o->block);
    rdc_lex_free(&o->lex);
    free(o);
    assert(live);
    --live;
}

static RdcSessionInput parse_bytes(const char *s, size_t len) {
    Owner *o = calloc(1, sizeof *o + len);
    assert(o);
    ++live;
    memcpy(o->bytes, s, len);
    RdcSessionInput in = {.source = {o->bytes, len}, .owner = o, .release = release};
    RdcLexed *lex = &o->lex;
    assert(rdc_lex(o->bytes, len, lex) == RDC_LEX_OK && !lex->error_count);
    const RdcToken *first = lex->tokens;
    while (first->kind == RDC_NEWLINE) ++first;
    if (first->kind == RDC_FN || first->kind == RDC_STRUCT || first->kind == RDC_ENUM) {
        assert(rdc_parse_program(lex, &o->program) == RDC_PARSE_OK);
        assert(!o->program.errors && o->program.items);
        in.item = o->program.items;
    } else {
        /* Test adapter for the existing block entry point. Bracket tokens
         * preserve every original source offset, line and column. */
        size_t n = lex->token_count;
        RdcToken *t = calloc(n + 2, sizeof *t);
        assert(t);
        t[0].kind = RDC_LBRACE;
        memcpy(t + 1, lex->tokens, n * sizeof *t);
        t[n + 1] = t[n];
        t[n].kind = RDC_RBRACE;
        free(lex->tokens);
        lex->tokens = t;
        lex->token_count += 2;
        assert(rdc_parse_block(lex, &o->block) == RDC_PARSE_OK);
        assert(!o->block.errors && o->block.root);
        in.stmt = o->block.root->statements;
    }
    return in;
}

static RdcSessionInput parse(const char *s) {
    return parse_bytes(s, strlen(s));
}

static RdcSessionInput integer(const char *source) {
    RdcSessionInput in = parse(source);
    Owner *o = in.owner;
    o->types[0].kind = RDC_TY_I64;
    in.ty = o->types;
    in.placeholder = TEXT("0");
    return in;
}

static void commit(RdcSession *s, RdcSessionInput in) {
    assert(rdc_session_commit(s, &in) == RDC_SESSION_OK);
    assert(!in.owner && !in.release && !in.item && !in.stmt && !in.source.data);
}

static void rendered(const RdcSession *s, bool save, const char *expected, bool report) {
    size_t n;
    char *buf = save ? rdc_session_save(s, &n) : rdc_session_defs(s, &n);
    assert(buf && !buf[n]);
    same((RdcText){buf, n}, expected);
    if (report) assert(fwrite(buf, 1, n + 1, stdout) == n + 1);
    free(buf);
}

static void session(bool report) {
    RdcSession s = {0};
    commit(&s, parse(" // blank\n"));
    assert(!live && !s.top);
    RdcSessionInput fn = parse("  fn inc(x: i64) -> i64 {\n    return x + 1\n  }  ");
    const RdcItem *original = fn.item;
    commit(&s, fn);
    commit(&s, integer("let n: i64 = inc(2)"));
    commit(&s, integer("  var m: i64 = n  "));
    commit(&s, parse("m = m + 5"));
    commit(&s, parse("fn id(v: i64) -> i64 { return v }"));
    commit(&s, parse("m"));
    assert(live == 4 && s.binding_count == 2);
    assert(s.items->ast == original && !original->next && s.items->next == s.last_item);
    assert(rdc_range_span(original->range).start.column == 3);
    same(original->as.function.params->name->as.text, "x");
    assert(original->as.function.body->statements->kind == RDC_STMT_RETURN);
    RdcSessionBinding *n = s.bindings, *m = n->next;
    assert(!n->mutable && m->mutable && !m->next && m->ty->kind == RDC_TY_I64);
    assert(m->type_ast->range.first->span.start.column == 10);
    same(m->type_ast->range.first->as.text, "i64");
    same(m->literal, "0");
    RdcLiteralUpdate updates[] = {
        {TEXT("n"), TEXT("3")}, {TEXT("missing"), TEXT("ignored")},
        {TEXT("m"), TEXT("3")}, {TEXT("m"), TEXT("8")}
    };
    assert(rdc_session_update(&s, updates, 4) == RDC_SESSION_OK);
    same(n->literal, "3");
    same(m->literal, "8");
    if (report) assert(fwrite(m->literal.data, 1, m->literal.len, stdout) == 1 && !putchar(0));

    RdcSessionInput duplicate = integer("let n: i64 = 9");
    assert(rdc_session_commit(&s, &duplicate) == RDC_SESSION_DUPLICATE && duplicate.owner);
    rdc_session_discard(&duplicate);
    duplicate = parse("fn inc(x: i64) -> i64 { return x }");
    assert(rdc_session_commit(&s, &duplicate) == RDC_SESSION_DUPLICATE && duplicate.owner);
    rdc_session_discard(&duplicate);

    /* Caller discards failed checks and unsuccessful executions. */
    RdcSessionInput failed = parse("let bad: i64 = false");
    rdc_session_discard(&failed);
    failed = parse("m = false");
    rdc_session_discard(&failed);
    failed = parse("1 / 0");
    rdc_session_discard(&failed);
    assert(live == 4 && s.binding_count == 2);
    same(m->literal, "8");
    rendered(&s, false, "fn inc(x: i64) -> i64 {\nfn id(v: i64) -> i64 { return v }\n"
             "let n: i64\nvar m: i64", report);
    rendered(&s, true, "fn inc(x: i64) -> i64 {\n    return x + 1\n  }\n\n"
             "fn id(v: i64) -> i64 { return v }\n\nfn main() -> !void {\n"
             "    let n: i64 = inc(2)\n    var m: i64 = n\n    m = m + 5\n    m\n}\n", report);

    RdcText *names;
    size_t count;
    assert(rdc_session_snapshot_names(&s, TEXT("m"), &names, &count) == RDC_SESSION_OK);
    assert(count == 2);
    same(names[0], "n");
    same(names[1], "m");
    free(names);
    assert(rdc_session_snapshot_names(&s, TEXT("z"), &names, &count) == RDC_SESSION_OK);
    assert(count == 3);
    same(names[2], "z");
    free(names);

    RdcLiteralUpdate swap[] = {{n->name, m->literal}, {m->name, n->literal}};
    assert(rdc_session_update(&s, swap, 2) == RDC_SESSION_OK);
    same(n->literal, "8");
    same(m->literal, "3");
    RdcLiteralUpdate bad[] = {{n->name, TEXT("0")}, {m->name, {0}}};
    assert(rdc_session_update(&s, bad, 2) == RDC_SESSION_INVALID);
    same(n->literal, "8");
    same(m->literal, "3");

    rdc_session_reset(&s);
    assert(!live && !s.top && !s.items && !s.body && !s.bindings && !s.binding_count);
    assert(rdc_session_snapshot_names(&s, (RdcText){0}, &names, &count) == RDC_SESSION_OK);
    assert(!names && !count);
    rendered(&s, false, "", report);
    rendered(&s, true, "fn main() -> !void {\n}\n", report);
    commit(&s, integer("let n: i64 = 2"));
    rdc_session_reset(&s);
    rdc_session_reset(&s);
    assert(!live);
}

static void retained_types(bool report) {
    RdcSession s = {0};
    commit(&s, parse("struct Row { x: i64 }"));
    RdcSessionInput in = parse("let rows: {str: [Row]} = {}");
    RdcTy *t = ((Owner *)in.owner)->types;
    t[0] = (RdcTy){.kind = RDC_TY_MAP, .as.map = {t + 1, t + 2}};
    t[1].kind = RDC_TY_STR;
    t[2] = (RdcTy){.kind = RDC_TY_LIST, .as.inner = t + 3};
    t[3] = (RdcTy){.kind = RDC_TY_STRUCT, .as.name = s.items->ast->name->as.text};
    in.ty = t;
    char placeholder[] = "{}";
    in.placeholder = (RdcText){placeholder, 2};
    const RdcType *original = in.stmt->as.binding.type;
    commit(&s, in);
    placeholder[0] = '?';
    assert(s.bindings->type_ast == original && original->kind == RDC_TYPE_MAP);
    same(s.bindings->literal, "{}");
    RdcSessionInput duplicate = parse("struct Row { y: bool }");
    assert(rdc_session_commit(&s, &duplicate) == RDC_SESSION_DUPLICATE);
    rdc_session_discard(&duplicate);
    commit(&s, parse("enum Row { R }"));
    commit(&s, parse("fn Row() -> i64 { return 2 }"));
    rendered(&s, false, "struct Row { x: i64 }\nenum Row { R }\n"
             "fn Row() -> i64 { return 2 }\nlet rows: {str: [Row]}", report);
    rdc_session_reset(&s);
    assert(!live);
}

static void invalid_inputs(void) {
    RdcSession s = {0};
    RdcSessionInput in = parse("let x: i64 = 1");
    assert(rdc_session_commit(&s, &in) == RDC_SESSION_INVALID && in.owner);
    in.ty = ((Owner *)in.owner)->types;
    assert(rdc_session_commit(&s, &in) == RDC_SESSION_INVALID && in.owner);
    in.placeholder = TEXT("0");
    in.release = NULL;
    assert(rdc_session_commit(&s, &in) == RDC_SESSION_INVALID && in.owner);
    in.release = release;
    rdc_session_discard(&in);
    in = parse("struct A {} struct B {}");
    assert(rdc_session_commit(&s, &in) == RDC_SESSION_INVALID && in.owner);
    rdc_session_discard(&in);
    in = parse("x\ny");
    assert(rdc_session_commit(&s, &in) == RDC_SESSION_INVALID && in.owner);
    rdc_session_discard(&in);
    assert(!s.top && !s.items && !s.bindings && !s.body && !live);
}

static void source_and_reset(void) {
    RdcSession s = {0};
    commit(&s, parse(" \r\nfn f() -> void {\r\n}\r\n"));
    commit(&s, parse(" if true {\r\n\r\n    f()\r\n}  "));
    rendered(&s, false, "fn f() -> void {", false);
    rendered(&s, true, "fn f() -> void {\r\n}\n\nfn main() -> !void {\n"
             "    if true {\n    \n        f()\n    }\n}\n", false);
    rdc_session_reset(&s);

    const char embedded[] = "1 // a\0b\xc2\x85\u00a0\u1680\u2000\u2028\u2029\u202f\u205f\u3000";
    commit(&s, parse_bytes(embedded, sizeof embedded - 1));
    assert(s.body->source.len == 8 && !memcmp(s.body->source.data, embedded, 8));
    rdc_session_reset(&s);

    commit(&s, integer("let __repl_value: i64 = 4"));
    RdcLiteralUpdate result = {TEXT("__repl_value"), TEXT("4")};
    assert(rdc_session_update(&s, &result, 1) == RDC_SESSION_OK);
    same(s.bindings->literal, "0");
    assert(rdc_session_update(&s, &result, SIZE_MAX) == RDC_SESSION_NO_MEMORY);
    rdc_session_reset(&s);

    RdcSessionInput expression = parse("1");
    for (size_t i = 0; i < 20000; ++i) {
        RdcSessionInput borrowed = {.source = expression.source, .stmt = expression.stmt};
        commit(&s, borrowed);
    }
    rdc_session_discard(&expression);
    size_t n;
    char *out = rdc_session_save(&s, &n);
    assert(out && n == 20000 * 6 + strlen("fn main() -> !void {\n}\n"));
    free(out);
    rdc_session_reset(&s);
    assert(!live);
}

int main(int argc, char **argv) {
    bool report = argc == 2 && !strcmp(argv[1], "--report");
    session(report);
    retained_types(report);
    invalid_inputs();
    source_and_reset();
    return 0;
}
