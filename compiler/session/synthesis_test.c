#include "synthesis.h"
#include "test_input.h"
#include "../tests/block_dump.h"

static const RdcTy i64 = {.kind = RDC_TY_I64};
static const RdcTy nothing = {.kind = RDC_TY_VOID};

static bool dummy(RdcRange r) {
    RdcSpan span = rdc_range_span(r);
    return !span.start.offset && !span.end.offset && span.start.line == 1 &&
           span.end.line == 1 && span.start.column == 1 && span.end.column == 1;
}

static const RdcStmt *body(const RdcSessionProgram *p) {
    const RdcItem *main_fn = p->items;
    while (main_fn->next) main_fn = main_fn->next;
    same(main_fn->name->as.text, "main");
    assert(main_fn->kind == RDC_ITEM_FN && !main_fn->as.function.params && dummy(main_fn->range));
    const RdcType *ret = main_fn->as.function.ret;
    assert(ret->kind == RDC_TYPE_RESULT && dummy(ret->range));
    assert(ret->children->kind == RDC_TYPE_NAMED && dummy(ret->children->range));
    same(ret->children->range.first->as.text, "void");
    assert(dummy(main_fn->as.function.body->range));
    return main_fn->as.function.body->statements;
}

/* Use the existing block and type comparison records for fixture functions. */
static void functions(const RdcItem *items) {
    (void)error_record;
    for (const RdcItem *i = items; i; i = i->next) {
        assert(i->kind == RDC_ITEM_FN);
        line(i->range, "Fn", i->name);
        for (RdcField *f = i->as.function.params; f; f = f->next) {
            line((RdcRange){f->name, f->name}, "Field", f->name);
            types(f->type);
        }
        types(i->as.function.ret);
        assert(!dump_block(i->as.function.body));
    }
}

static void report(const RdcSessionProgram *p, char **paths) {
    RdcText snap = paths ? (RdcText){paths[0], strlen(paths[0])} : TEXT("snap");
    RdcText display = paths ? (RdcText){paths[1], strlen(paths[1])} : TEXT("result");
    char *c;
    assert(rdc_session_epilogue(p, snap, display, &c) == RDC_SESSION_OK);
    if (paths) assert(fwrite(c, 1, strlen(c) + 1, stdout) == strlen(c) + 1);
    free(c);
}

static void fixture(char **paths) {
    RdcSession s = {0};
    RdcSessionProgram p;
    assert(rdc_session_program(&s, NULL, NULL, &p) == RDC_SESSION_OK);
    assert(!body(&p));
    char *c;
    assert(rdc_session_epilogue(&p, TEXT("s"), TEXT("r"), &c) == RDC_SESSION_INVALID && !c);
    rdc_session_program_free(&p);

    RdcSessionInput first = parse("print(\"once\")");
    assert(rdc_session_eval_program(&s, first.stmt, &nothing, &p) == RDC_SESSION_OK);
    assert(body(&p)->kind == RDC_STMT_EXPR && !p.result_name.len && !p.snapshot_count);
    report(&p, paths);
    rdc_session_program_free(&p);
    commit(&s, first);

    RdcSessionInput fn = parse("fn inc(x: i64) -> i64 { return x + 1 }");
    assert(rdc_session_program(&s, fn.item, NULL, &p) == RDC_SESSION_OK);
    assert(p.items != fn.item && p.items->next && !fn.item->next && !body(&p));
    rdc_session_program_free(&p);
    commit(&s, fn);

    RdcSessionInput n = integer("let n: i64 = 1");
    assert(rdc_session_eval_program(&s, n.stmt, NULL, &p) == RDC_SESSION_OK);
    assert(p.snapshot_count == 1 && !body(&p)->next);
    same(p.snapshot_names[0], "n");
    report(&p, paths);
    rdc_session_program_free(&p);
    commit(&s, n);
    RdcLiteralUpdate updates[] = {{TEXT("n"), TEXT("1")}, {TEXT("m"), TEXT("2")}};
    assert(rdc_session_update(&s, updates, 1) == RDC_SESSION_OK);

    RdcSessionInput m = integer("var m: i64 = 2");
    assert(rdc_session_eval_program(&s, m.stmt, NULL, &p) == RDC_SESSION_OK);
    assert(p.snapshot_count == 2);
    same(p.snapshot_names[1], "m");
    report(&p, paths);
    rdc_session_program_free(&p);
    commit(&s, m);
    assert(rdc_session_update(&s, updates, 2) == RDC_SESSION_OK);

    RdcSessionInput assign = parse("m = inc(m)");
    assert(rdc_session_eval_program(&s, assign.stmt, NULL, &p) == RDC_SESSION_OK);
    assert(body(&p)->next->as.binding.value->range.first->as.integer == 2);
    assert(body(&p)->next->next->kind == RDC_STMT_ASSIGN);
    report(&p, paths);
    rdc_session_program_free(&p);
    commit(&s, assign);
    updates[1].literal = TEXT("3");
    assert(rdc_session_update(&s, updates, 2) == RDC_SESSION_OK);

    RdcSessionInput expr = parse("  m + n");
    assert(rdc_session_program(&s, NULL, expr.stmt, &p) == RDC_SESSION_OK);
    assert(body(&p)->next->next->kind == RDC_STMT_EXPR && !p.result_name.len);
    rdc_session_program_free(&p);
    assert(rdc_session_eval_program(&s, expr.stmt, &i64, &p) == RDC_SESSION_OK);
    const RdcStmt *a = body(&p), *b = a->next, *capture = b->next;
    assert(a->kind == RDC_STMT_LET && b->kind == RDC_STMT_VAR);
    assert(dummy(a->range) && dummy(b->range) && !dummy(a->as.binding.type->range));
    assert(a->as.binding.type->range.first == s.bindings->type_ast->range.first);
    assert(a->as.binding.value->range.first->as.integer == 1);
    assert(b->as.binding.value->range.first->as.integer == 3);
    assert(!capture->next && capture->kind == RDC_STMT_LET && p.snapshot_count == 2);
    same(p.result_name, "__repl_value");
    same(capture->as.binding.name->as.text, "__repl_value");
    assert(capture->range.first == expr.stmt->range.first && capture->range.last == expr.stmt->range.last);
    assert(capture->as.binding.value == expr.stmt->as.expr && expr.stmt->kind == RDC_STMT_EXPR);
    assert(dummy(capture->as.binding.type->range) && !s.items->ast->next);
    report(&p, paths);
    if (paths) functions(p.items);
    rdc_session_program_free(&p);
    rdc_session_program_free(&p);
    rdc_session_discard(&expr);
    rdc_session_reset(&s);
    assert(!live);
}

static void capture_types(void) {
    RdcSession s = {0};
    RdcSessionProgram p;
    RdcSessionInput in = parse("value");
    const RdcTy unknown = {.kind = RDC_TY_UNKNOWN};
    const RdcTy handle = {.kind = RDC_TY_HANDLE, .as.inner = &unknown};
    const RdcTy list = {.kind = RDC_TY_LIST, .as.inner = &handle};
    const RdcTy row = {.kind = RDC_TY_STRUCT, .as.name = TEXT("fs.Entry")};
    const RdcTy map = {.kind = RDC_TY_MAP, .as.map = {&row, &list}};
    const RdcTy ty = {.kind = RDC_TY_RESULT, .as.inner = &map};
    assert(rdc_session_eval_program(&s, in.stmt, &ty, &p) == RDC_SESSION_OK);
    const RdcType *t = body(&p)->as.binding.type;
    assert(dummy(t->range) && t->kind == RDC_TYPE_RESULT && t->children->kind == RDC_TYPE_MAP);
    t = t->children->children;
    same(t->range.first->as.text, "fs");
    same(t->member->as.text, "Entry");
    assert(t->next->kind == RDC_TYPE_LIST);
    t = t->next->children;
    same(t->range.first->as.text, "task");
    same(t->member->as.text, "Handle");
    same(t->children->range.first->as.text, "i64");
    rdc_session_program_free(&p);
    RdcTy deep[257];
    deep[0] = i64;
    for (size_t i = 1; i < 257; ++i)
        deep[i] = (RdcTy){.kind = RDC_TY_LIST, .as.inner = deep + i - 1};
    assert(rdc_session_eval_program(&s, in.stmt, deep + 255, &p) == RDC_SESSION_OK);
    rdc_session_program_free(&p);
    assert(rdc_session_eval_program(&s, in.stmt, deep + 256, &p) == RDC_SESSION_INVALID);
    assert(!p.storage && !p.items);
    rdc_session_discard(&in);
}

static void restored(void) {
    RdcSession s = {0};
    RdcSessionProgram p;
    RdcSessionInput split = parse("let words: [str] = \"a,b\".split(\",\")");
    assert(rdc_session_eval_program(&s, split.stmt, NULL, &p) == RDC_SESSION_OK);
    assert(p.snapshot_count == 1);
    same(p.snapshot_names[0], "words");
    char *c;
    assert(rdc_session_epilogue(&p, TEXT("s"), (RdcText){0}, &c) == RDC_SESSION_OK);
    assert(strstr(c, "RdVal __repl_vals[] = {words}"));
    free(c);
    rdc_session_program_free(&p);
    rdc_session_discard(&split);

    commit(&s, parse("struct Point { x: i64 }"));
    RdcSessionInput point = parse("let pt: Point = Point { x: 4 }");
    Owner *o = point.owner;
    o->types[0] = (RdcTy){.kind = RDC_TY_STRUCT, .as.name = TEXT("Point")};
    point.ty = o->types;
    point.placeholder = TEXT("Point { x: 0 }");
    commit(&s, point);
    RdcSessionInput candidate = parse("enum E { A }");
    RdcSessionInput extra = parse("pt\npt.x");
    assert(rdc_session_program(&s, candidate.item, extra.stmt, &p) == RDC_SESSION_OK);
    assert(p.items->kind == RDC_ITEM_STRUCT && p.items->next->kind == RDC_ITEM_ENUM);
    const RdcStmt *r = body(&p);
    assert(r->next != extra.stmt && r->next->next != extra.stmt->next);
    assert(r->next->next->as.expr == extra.stmt->next->as.expr);
    RdcLiteralUpdate u = {TEXT("pt"), TEXT("Point { x: 4 }")};
    assert(rdc_session_update(&s, &u, 1) == RDC_SESSION_OK);
    const RdcExpr *value = r->as.binding.value;
    same(value->as.sequence.base->range.first->as.text, "Point");
    assert(value->as.sequence.args->value->range.first->as.integer == 0);
    rdc_session_program_free(&p);
    rdc_session_discard(&extra);
    rdc_session_discard(&candidate);
    const RdcText bad[] = {TEXT("1\n2"), TEXT("("), TEXT("\xff"), TEXT("let x: i64 = 3")};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; ++i) {
        u.literal = bad[i];
        assert(rdc_session_update(&s, &u, 1) == RDC_SESSION_OK);
        assert(rdc_session_program(&s, NULL, NULL, &p) == RDC_SESSION_INVALID);
        assert(!p.storage && !p.items);
    }
    rdc_session_reset(&s);
    assert(!live);
}

static void collisions(void) {
    RdcSession s = {0};
    RdcSessionProgram p;
    RdcSessionInput in = parse("fn main() -> void {}");
    assert(rdc_session_program(&s, in.item, NULL, &p) == RDC_SESSION_DUPLICATE);
    rdc_session_discard(&in);
    commit(&s, integer("let __repl_value: i64 = 4"));
    in = parse("1");
    assert(rdc_session_eval_program(&s, in.stmt, &i64, &p) == RDC_SESSION_DUPLICATE);
    assert(!p.items && !p.storage && !p.snapshot_names);
    rdc_session_discard(&in);
    in = integer("var __repl_value: i64 = 5");
    assert(rdc_session_eval_program(&s, in.stmt, NULL, &p) == RDC_SESSION_DUPLICATE);
    rdc_session_discard(&in);
    rdc_session_reset(&s);

    in = integer("let n: i64 = 1");
    assert(rdc_session_eval_program(&s, in.stmt, NULL, &p) == RDC_SESSION_OK);
    char *c;
    assert(rdc_session_epilogue(&p, TEXT("a\0b"), TEXT("r"), &c) == RDC_SESSION_INVALID && !c);
    const RdcText bad[] = {TEXT("__repl_names"), TEXT("__repl_vals"), TEXT("RdVal"), TEXT("int"),
                           TEXT("rd_repl_write_snapshot"), TEXT("n};"), TEXT("1bad"), TEXT("a\0b")};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; ++i) {
        p.snapshot_names[0] = bad[i];
        assert(rdc_session_epilogue(&p, TEXT("s"), TEXT("r"), &c) == RDC_SESSION_INVALID && !c);
    }
    rdc_session_program_free(&p);
    rdc_session_discard(&in);
    in = parse("42");
    assert(rdc_session_eval_program(&s, in.stmt, &i64, &p) == RDC_SESSION_OK);
    assert(rdc_session_epilogue(&p, TEXT("s"), TEXT("s"), &c) == RDC_SESSION_INVALID && !c);
    assert(rdc_session_epilogue(&p, TEXT("a\"b\\c"), TEXT("r\n9"), &c) == RDC_SESSION_OK);
    assert(!strcmp(c, "    rd_repl_write_snapshot(\"a\\\"b\\\\c\", 0, NULL, NULL);\n"
                      "    rd_repl_write_display(\"r\\0129\", __repl_value);\n"));
    free(c);
    rdc_session_program_free(&p);
    rdc_session_discard(&in);
    assert(!live);
}

int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "--formatted")) {
        RdcSessionInput in = parse(argv[2]);
        functions(in.item);
        rdc_session_discard(&in);
        return 0;
    }
    fixture(argc == 4 && !strcmp(argv[1], "--report") ? argv + 2 : NULL);
    capture_types();
    restored();
    collisions();
    return 0;
}
