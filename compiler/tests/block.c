#include "../block.h"

#include <assert.h>
#include <string.h>

static RdcLexed lexed;
static RdcParsedBlock parsed;

static void same(RdcText text, const char *expected) {
    assert(text.len == strlen(expected));
    assert(!memcmp(text.data, expected, text.len));
}

static RdcStmt *parse(const char *source, const char *first_error) {
    rdc_block_free(&parsed);
    rdc_lex_free(&lexed);
    assert(rdc_lex(source, strlen(source), &lexed) == RDC_LEX_OK && !lexed.error_count);
    assert(rdc_parse_block(&lexed, &parsed) == RDC_PARSE_OK);
    if (first_error) {
        assert(parsed.errors);
        same(parsed.errors->diagnostic.code, first_error);
    } else {
        assert(parsed.root && !parsed.errors);
    }
    return parsed.root ? parsed.root->statements : NULL;
}

static void check_body(void) {
    RdcStmt *s = parse("{let a: [i64] = [1, 2]\nvar n: i64 = 0\n"
                       "for i: i64 in 0..a.len() where i > 0 { a[i] = i }\n"
                       "while flag { if done { break } else if ready { continue } else { f() } }\n"
                       "return n } fn", NULL);
    assert(parsed.next->kind == RDC_FN);
    assert(s->kind == RDC_STMT_LET && s->as.binding.type->kind == RDC_TYPE_LIST);
    s = s->next;
    assert(s->kind == RDC_STMT_VAR && s->as.binding.value->range.first->as.integer == 0);
    s = s->next;
    assert(s->kind == RDC_STMT_FOR && s->as.loop.end->kind == RDC_EXPR_CALL);
    assert(s->as.loop.filter->as.pair.op->kind == RDC_GT);
    RdcStmt *assign = s->as.loop.body->statements;
    assert(assign->kind == RDC_STMT_ASSIGN && assign->as.assign.target->kind == RDC_EXPR_INDEX);
    s = s->next;
    assert(s->kind == RDC_STMT_WHILE);
    RdcStmt *branch = s->as.control.body->statements;
    assert(branch->kind == RDC_STMT_IF && branch->as.control.body->statements->kind == RDC_STMT_BREAK);
    assert(branch->as.control.else_if->range.last == branch->range.last);
    branch = branch->as.control.else_if;
    assert(branch->as.control.body->statements->kind == RDC_STMT_CONTINUE);
    assert(branch->as.control.otherwise->statements->kind == RDC_STMT_EXPR);
    s = s->next;
    assert(s->kind == RDC_STMT_RETURN && s->as.expr && !s->next);
    assert(rdc_range_span(s->range).start.line == 5);
}

static void check_match(void) {
    RdcStmt *s = parse("{match val { Pair(x: i64, y: !T,) => n = x, None => return 0,\n"
                       "true => ping(), _ => { return } }}", NULL);
    assert(s->kind == RDC_STMT_MATCH);
    RdcMatchArm *a = s->as.match.arms;
    assert(a->kind == RDC_PATTERN_VARIANT && a->bindings->next->type->kind == RDC_TYPE_RESULT);
    assert(a->statement->kind == RDC_STMT_ASSIGN);
    a = a->next;
    assert(!a->bindings && a->statement->kind == RDC_STMT_RETURN);
    a = a->next;
    assert(a->kind == RDC_PATTERN_BOOL && a->statement->kind == RDC_STMT_EXPR);
    a = a->next;
    assert(a->kind == RDC_PATTERN_WILDCARD && a->block && !a->statement && !a->next);
    assert(!a->block->statements->as.expr);
}

static void check_recovery(void) {
    RdcStmt *s = parse("{let n = 2\nvar b = false\nreturn true x\nreturn}", "E0134");
    RdcBlockError *e = parsed.errors;
    same(e->diagnostic.message, "missing type on `n`");
    e = e->next;
    same(e->diagnostic.fix, "write `var b: Type = ...` with an explicit type");
    e = e->next;
    same(e->diagnostic.code, "E0131");
    assert(!e->next && e->diagnostic.span.start.line == 3);
    assert(s->kind == RDC_STMT_RETURN && s->next->kind == RDC_STMT_RETURN && !s->next->as.expr);

    s = parse("{match x { true => break, false => continue, _ => { return } }\n"
              "let n: i64 = match x { true => 1, false => 2 }\nprint(n)}", "E0163");
    assert(s->as.match.arms->next->next->block && parsed.errors->next->next->next == NULL);
    assert(s->next->as.binding.value->kind == RDC_EXPR_RECOVERED);
    assert(s->next->next->kind == RDC_STMT_EXPR && parsed.next->kind == RDC_EOF);
    parse("{for item in xs\nmatch x { Pair(text) => 5\nreturn}", "E0140");
    same(parsed.errors->diagnostic.fix, "write `for item: Type in ...`");
    same(parsed.errors->next->diagnostic.fix, "write `Pair(text: Type)`");
    assert(parsed.root->statements->kind == RDC_STMT_RETURN);
    parse("{return", "E0132");
    assert(!parsed.root && parsed.next->kind == RDC_EOF);
    parse("x", "E0130");
    assert(!parsed.root && parsed.next == lexed.tokens);
}

static void check_limits(void) {
    static char buf[100000];
    const char branch[] = " else if x{}";
    strcpy(buf, "{if x {}");
    char *end = buf + strlen(buf);
    for (size_t i = 0; i < 8000; i++) {
        memcpy(end, branch, sizeof branch - 1);
        end += sizeof branch - 1;
    }
    strcpy(end, "}");
    RdcStmt *s = parse(buf, NULL);
    for (size_t i = 0; i < 8000; i++) s = s->as.control.else_if;
    assert(s && !s->as.control.else_if);

    strcpy(buf, "{");
    for (size_t i = 0; i < 255; i++) strcat(buf, "if x {");
    strcat(buf, "return");
    for (size_t i = 0; i < 256; i++) strcat(buf, "}");
    parse(buf, NULL);
    char *value = strstr(buf, "return");
    memcpy(value, "read()", 6);
    parse(buf, "E0166");
    assert(parsed.root && parsed.next->kind == RDC_EOF);
}

int main(void) {
    assert(rdc_parse_block(&lexed, &parsed) == RDC_PARSE_INVALID_TOKENS);
    check_body();
    check_match();
    check_recovery();
    check_limits();
    rdc_block_free(&parsed);
    assert(!parsed.root && !parsed.storage && !parsed.next && !parsed.errors);
    lexed.token_count--;
    assert(rdc_parse_block(&lexed, &parsed) == RDC_PARSE_INVALID_TOKENS);
    lexed.token_count++;
    rdc_lex_free(&lexed);
}
