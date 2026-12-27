#include "block_internal.h"

typedef enum { STRUCT_FIELD, ENUM_PAYLOAD, FN_PARAM } FieldContext;

/* The caller consumed the opening delimiter. A struct allows consecutive
 * fields without commas. Payloads and parameters require separators. */
static bool fields(Parser *p, FieldContext context, RdcField **tail) {
    static const struct {
        const char *name_code, *name_msg, *colon_code, *colon_msg;
        RdcTokenKind end;
        const char *end_code, *end_msg;
    } rules[] = {
        [STRUCT_FIELD] = {
            "E0105", "expected a field name", "E0106", "expected `:` after field name",
            RDC_RBRACE, "E0107", "expected `}` to close struct"
        },
        [ENUM_PAYLOAD] = {
            "E0112", "expected a payload name", "E0113", "expected `:` after payload name",
            RDC_RPAREN, "E0114", "expected `)` after variant payload"
        },
        [FN_PARAM] = {
            "E0119", "expected a parameter name", "E0120",
            "expected `:` and a type after the parameter name; every parameter is explicitly typed",
            RDC_RPAREN, "E0121", "expected `)` after parameters"
        }
    };
    newlines(p);
    while (p->at->kind != rules[context].end && p->at->kind != RDC_EOF) {
        const RdcToken *name = p->at;
        if (!expect(p, RDC_IDENT, rules[context].name_code, rules[context].name_msg) ||
            !expect(p, RDC_COLON, rules[context].colon_code, rules[context].colon_msg)) return false;
        RdcType *type = rdc_consume_type(p, 0);
        if (!type) return false;
        RdcSyntaxCell *cell = rdc_syntax_alloc(p);
        if (!cell) return false;
        cell->payload = (RdcField){.name = name, .type = type};
        *tail = &cell->payload;
        tail = &cell->payload.next;
        if (!comma(p) && context != STRUCT_FIELD) break;
    }
    return expect(p, rules[context].end, rules[context].end_code, rules[context].end_msg);
}

static bool variants(Parser *p, RdcVariant **tail) {
    newlines(p);
    while (p->at->kind != RDC_RBRACE && p->at->kind != RDC_EOF) {
        const RdcToken *name = p->at;
        if (!expect(p, RDC_IDENT, "E0111", "expected a variant name")) return false;
        RdcSyntaxCell *cell = rdc_syntax_alloc(p);
        if (!cell) return false;
        cell->variant = (RdcVariant){.name = name};
        if (take(p, RDC_LPAREN) && !fields(p, ENUM_PAYLOAD, &cell->variant.payload)) return false;
        *tail = &cell->variant;
        tail = &cell->variant.next;
        comma(p);
    }
    return expect(p, RDC_RBRACE, "E0115", "expected `}` to close enum");
}

static bool function(Parser *p, RdcItem *item) {
    if (!expect(p, RDC_IDENT, "E0117", "expected a function name") ||
        !expect(p, RDC_LPAREN, "E0118", "expected `(` after function name") ||
        !fields(p, FN_PARAM, &item->as.function.params) ||
        !expect(p, RDC_ARROW, "E0122",
                "expected `->` and a return type; every function return is explicitly typed"))
        return false;
    item->as.function.ret = rdc_consume_type(p, 0);
    if (!item->as.function.ret) return false;
    item->as.function.body = rdc_consume_block(p, 0);
    return item->as.function.body != NULL;
}

bool rdc_item_start(RdcTokenKind kind) {
    return kind == RDC_STRUCT || kind == RDC_ENUM || kind == RDC_FN;
}

RdcItem *rdc_consume_item(Parser *p) {
    const RdcToken *start = p->at;
    if (!rdc_item_start(start->kind)) {
        report(p, start->span, "E0101", "expected `struct`, `enum`, or `fn` at the top level",
               "move this statement inside `fn main() -> !void { ... }`");
        return NULL;
    }
    p->at++;
    RdcSyntaxCell *cell = rdc_syntax_alloc(p);
    if (!cell) return NULL;
    RdcItem *item = &cell->item;
    if (start->kind == RDC_STRUCT) {
        *item = (RdcItem){.kind = RDC_ITEM_STRUCT, .as.fields = NULL};
        if (!expect(p, RDC_IDENT, "E0103", "expected a struct name") ||
            !expect(p, RDC_LBRACE, "E0104", "expected `{` after struct name") ||
            !fields(p, STRUCT_FIELD, &item->as.fields)) return NULL;
    } else if (start->kind == RDC_ENUM) {
        *item = (RdcItem){.kind = RDC_ITEM_ENUM, .as.variants = NULL};
        if (!expect(p, RDC_IDENT, "E0109", "expected an enum name") ||
            !expect(p, RDC_LBRACE, "E0110", "expected `{` after enum name") ||
            !variants(p, &item->as.variants)) return NULL;
    } else {
        *item = (RdcItem){.kind = RDC_ITEM_FN, .as.function = {0}};
        if (!function(p, item)) return NULL;
    }
    item->range = (RdcRange){start, p->at - 1};
    item->name = start + 1;
    return item;
}

RdcParseStatus rdc_parse_program(const RdcLexed *lexed, RdcParsedProgram *out) {
    *out = (RdcParsedProgram){0};
    RdcParseStatus status = rdc_parser_start(lexed, &out->storage);
    if (status != RDC_PARSE_OK) return status;
    Parser *p = &out->storage->parser;
    RdcItem **tail = &out->items;
    newlines(p);
    while (p->at->kind != RDC_EOF) {
        RdcItem *item = rdc_consume_item(p);
        if (p->oom) {
            rdc_program_free(out);
            return RDC_PARSE_NO_MEMORY;
        }
        if (item) {
            *tail = item;
            tail = &item->next;
        } else {
            /* Resume at the next keyword, even on this line. A failed
             * declaration has already consumed its own keyword. */
            while (p->at->kind != RDC_EOF && !rdc_item_start(p->at->kind)) p->at++;
        }
        newlines(p);
    }
    out->errors = out->storage->errors;
    return RDC_PARSE_OK;
}

void rdc_program_free(RdcParsedProgram *out) {
    rdc_parser_free(out->storage);
    *out = (RdcParsedProgram){0};
}
