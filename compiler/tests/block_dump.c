/* Test-only preorder records for the block comparison. */
#include "../block.h"
#include "ast_dump.h"

static int dump_block(const RdcBlock *b);

static void line(RdcRange range, const char *tag, const RdcToken *id) {
    record(rdc_range_span(range), tag);
    if (id) name(id, NULL);
    putchar('\n');
}

static void dump_pattern(const RdcMatchArm *arm) {
    const RdcToken *first = arm->pattern.first;
    switch (arm->kind) {
        case RDC_PATTERN_WILDCARD: line(arm->pattern, "Wildcard", NULL); break;
        case RDC_PATTERN_BOOL:
            line(arm->pattern, first->kind == RDC_TRUE ? "true" : "false", NULL);
            break;
        case RDC_PATTERN_VARIANT:
            line(arm->pattern, "Variant", first);
            for (const RdcPayload *b = arm->bindings; b; b = b->next) {
                fputs("Payload", stdout);
                name(b->name, NULL);
                putchar('\n');
                types(b->type);
            }
            break;
    }
}

static int dump_stmt(const RdcStmt *s) {
    static const char *const tags[] = {
        [RDC_STMT_LET] = "Let", [RDC_STMT_VAR] = "Var", [RDC_STMT_ASSIGN] = "Assign",
        [RDC_STMT_RETURN] = "Return", [RDC_STMT_BREAK] = "Break", [RDC_STMT_CONTINUE] = "Continue",
        [RDC_STMT_EXPR] = "Expr", [RDC_STMT_IF] = "If", [RDC_STMT_WHILE] = "While",
        [RDC_STMT_FOR] = "For", [RDC_STMT_MATCH] = "Match"
    };
    while (s) {
        const RdcToken *id = NULL;
        if (s->kind == RDC_STMT_LET || s->kind == RDC_STMT_VAR) id = s->as.binding.name;
        if (s->kind == RDC_STMT_FOR) id = s->as.loop.name;
        line(s->range, tags[s->kind], id);
        switch (s->kind) {
            case RDC_STMT_LET: case RDC_STMT_VAR:
                types(s->as.binding.type);
                return dump(s->as.binding.value, 0);
            case RDC_STMT_ASSIGN:
                if (dump(s->as.assign.target, 0)) return 2;
                return dump(s->as.assign.value, 0);
            case RDC_STMT_RETURN: case RDC_STMT_EXPR:
                return s->as.expr ? dump(s->as.expr, 0) : 0;
            case RDC_STMT_BREAK: case RDC_STMT_CONTINUE: return 0;
            case RDC_STMT_IF: case RDC_STMT_WHILE:
                if (dump(s->as.control.condition, 0) || dump_block(s->as.control.body)) return 2;
                if (s->as.control.otherwise) return dump_block(s->as.control.otherwise);
                s = s->as.control.else_if;
                break;
            case RDC_STMT_FOR:
                types(s->as.loop.type);
                if (s->as.loop.end) {
                    RdcRange dots = {s->as.loop.iter->range.last + 1, s->as.loop.end->range.last};
                    line(dots, "Range", NULL);
                }
                if (dump(s->as.loop.iter, 0)) return 2;
                if (s->as.loop.end && dump(s->as.loop.end, 0)) return 2;
                if (s->as.loop.filter && dump(s->as.loop.filter, 0)) return 2;
                return dump_block(s->as.loop.body);
            case RDC_STMT_MATCH:
                if (dump(s->as.match.value, 0)) return 2;
                for (const RdcMatchArm *a = s->as.match.arms; a; a = a->next) {
                    line(a->range, "Arm", NULL);
                    dump_pattern(a);
                    if (a->block ? dump_block(a->block) : dump_stmt(a->statement)) return 2;
                }
                return 0;
        }
    }
    return 0;
}

static int dump_block(const RdcBlock *b) {
    line(b->range, "Block", NULL);
    for (const RdcStmt *s = b->statements; s; s = s->next) {
        if (dump_stmt(s)) return 2;
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    RdcLexed lexed;
    if (rdc_lex(argv[1], strlen(argv[1]), &lexed) != RDC_LEX_OK) return 2;
    RdcParsedBlock parsed;
    int status = 2;
    if (!lexed.error_count && rdc_parse_block(&lexed, &parsed) == RDC_PARSE_OK) {
        status = parsed.root ? dump_block(parsed.root) : 0;
        if (!status && parsed.errors) {
            for (RdcBlockError *e = parsed.errors; e; e = e->next) error_record(e->diagnostic);
            status = 1;
        }
        rdc_block_free(&parsed);
    }
    rdc_lex_free(&lexed);
    return fflush(stdout) || ferror(stdout) ? 2 : status;
}
