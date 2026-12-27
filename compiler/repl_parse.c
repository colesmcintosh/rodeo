#include "repl_parse.h"
#include "block_internal.h"

#include <string.h>

/* Rust str::trim_end uses Unicode White_Space, independent of the C locale.
 * Every such scalar has a one-, two- or three-byte UTF-8 encoding. */
static size_t trim_end(const unsigned char *s, size_t len) {
    while (len) {
        size_t i = len - 1;
        while (i && (s[i] & 0xc0) == 0x80) i--;
        unsigned c;
        switch (len - i) {
            /* Before lexing, malformed sequences must never count as
             * whitespace. Only these lead bytes can begin White_Space. */
            case 1:
                if (s[i] >= 0x80) return len;
                c = s[i];
                break;
            case 2:
                if (s[i] != 0xc2) return len;
                c = ((s[i] & 31u) << 6) | (s[i + 1] & 63u);
                break;
            case 3:
                if (s[i] < 0xe1 || s[i] > 0xe3) return len;
                c = ((s[i] & 15u) << 12) | ((s[i + 1] & 63u) << 6) | (s[i + 2] & 63u);
                break;
            default: return len;
        }
        if (!((c >= 9 && c <= 13) || c == 32 || c == 0x85 || c == 0xa0 ||
              c == 0x1680 || (c >= 0x2000 && c <= 0x200a) || c == 0x2028 ||
              c == 0x2029 || c == 0x202f || c == 0x205f || c == 0x3000)) break;
        len = i;
    }
    return len;
}

bool rdc_repl_blank(const char *source, size_t len) {
    return trim_end((const unsigned char *)source, len) == 0;
}

/* The release parser uses signed 32-bit balances. Unsigned updates give
 * the same wrapping behavior without signed overflow in C. */
static bool positive_balance(uint32_t balance) {
    return balance != 0 && balance <= INT32_MAX;
}

bool rdc_repl_needs_more(const char *source, size_t len) {
    const unsigned char *s = (const unsigned char *)source;
    /* Count each kind independently. An unmatched closing delimiter can
     * cancel a later opening one, and nesting order does not matter here. */
    uint32_t paren = 0, brace = 0, bracket = 0;
    size_t i = 0;
    while (i < len) {
        switch (s[i++]) {
            case '/':
                if (i < len && s[i] == '/') {
                    while (i < len && s[i] != '\n') i++;
                }
                break;
            case '"':
                /* Only ASCII bytes can be quotes or backslashes. */
                while (i < len) {
                    unsigned char c = s[i++];
                    if (c == '"') break;
                    if (c == '\\' && i < len) i++;
                }
                break;
            case '(': paren++; break;
            case ')': paren--; break;
            case '{': brace++; break;
            case '}': brace--; break;
            case '[': bracket++; break;
            case ']': bracket--; break;
            default: break;
        }
    }
    if (positive_balance(paren) || positive_balance(brace) || positive_balance(bracket)) return true;
    /* The suffix test uses the original text, including comments and
     * unfinished strings. All multi-character operators end in this set. */
    len = trim_end(s, len);
    return len && s[len - 1] && strchr("+-*/%=<>!&|,.:", s[len - 1]) != NULL;
}

RdcParseStatus rdc_parse_repl(const RdcLexed *lexed, RdcParsedRepl *out) {
    *out = (RdcParsedRepl){0};
    RdcParseStatus status = rdc_parser_start(lexed, &out->storage);
    if (status != RDC_PARSE_OK) return status;
    Parser *p = &out->storage->parser;
    newlines(p);
    if (rdc_item_start(p->at->kind)) {
        out->as.item = rdc_consume_item(p);
        if (out->as.item) out->kind = RDC_REPL_ITEM;
    } else if (p->at->kind != RDC_EOF) {
        out->as.stmt = rdc_consume_stmt(p, 0);
        if (out->as.stmt) out->kind = RDC_REPL_STMT;
    }
    /* No top-level recovery. Even after a failed parse the next token can
     * produce a second diagnostic for trailing input. */
    newlines(p);
    if (!p->oom && p->at->kind != RDC_EOF) {
        report(p, p->at->span, "E0167", "unexpected input after the REPL entry",
               "enter one definition, statement, or expression at a time");
    }
    if (p->oom) {
        rdc_repl_free(out);
        return RDC_PARSE_NO_MEMORY;
    }
    out->errors = out->storage->errors;
    return RDC_PARSE_OK;
}

void rdc_repl_free(RdcParsedRepl *out) {
    rdc_parser_free(out->storage);
    *out = (RdcParsedRepl){0};
}
