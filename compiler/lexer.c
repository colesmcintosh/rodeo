#include "lexer.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *source;
    size_t len, byte;
    RdcPosition pos;
    RdcLexed *out;
    size_t token_cap, error_cap;
} Lexer;

static size_t scalar_width(int c) {
    if (c < 0x80) return 1;
    if (c < 0xe0) return 2;
    return c < 0xf0 ? 3u : 4u;
}

/* Validate before producing anything, including for comments and strings.
 * Limit the second byte to exclude overlong encodings, surrogates and values
 * above U+10FFFF. */
static bool valid_utf8(const char *s, size_t len) {
    const unsigned char *p = (const unsigned char *)s;
    while (len) {
        unsigned char c = *p++;
        len--;
        if (c < 0x80) continue;
        if (c < 0xc2 || c > 0xf4) return false;
        size_t extra = scalar_width(c) - 1;
        if (len < extra) return false;
        if ((c == 0xe0 && p[0] < 0xa0) || (c == 0xed && p[0] >= 0xa0) ||
            (c == 0xf0 && p[0] < 0x90) || (c == 0xf4 && p[0] >= 0x90)) return false;
        for (size_t i = 0; i < extra; ++i) {
            if ((p[i] & 0xc0) != 0x80) return false;
        }
        p += extra;
        len -= extra;
    }
    return true;
}

static int peek(const Lexer *l, size_t ahead) {
    if (ahead >= l->len - l->byte) return -1;
    return (unsigned char)l->source[l->byte + ahead];
}

/* Advance one validated scalar. Only ASCII characters have special meaning. */
static void advance(Lexer *l) {
    unsigned char c = (unsigned char)l->source[l->byte];
    l->byte += scalar_width(c);
    l->pos.offset++;
    if (c == '\n') {
        l->pos.line++;
        l->pos.column = 1;
    } else {
        l->pos.column++;
    }
}

static bool consume(Lexer *l, int c) {
    if (peek(l, 0) != c) return false;
    advance(l);
    return true;
}

static void *grow(void *ptr, size_t *capacity, size_t item_size) {
    if (*capacity > SIZE_MAX / 2 / item_size) return NULL;
    size_t next = *capacity ? *capacity * 2 : 8;
    void *result = realloc(ptr, next * item_size);
    if (result) *capacity = next;
    return result;
}

/* Fill any payload before the next emit, which may move the array. */
static RdcToken *emit(Lexer *l, RdcPosition start, RdcTokenKind kind) {
    RdcLexed *out = l->out;
    if (out->token_count == l->token_cap) {
        void *p = grow(out->tokens, &l->token_cap, sizeof *out->tokens);
        if (!p) return NULL;
        out->tokens = p;
    }
    RdcToken *token = &out->tokens[out->token_count++];
    *token = (RdcToken){.span = {start, l->pos}, .kind = kind};
    return token;
}

/* A spelling can be arbitrarily long and can include an embedded NUL. */
static bool error_text(Lexer *l, RdcPosition start, const char *code,
                       const char *prefix, RdcText text, const char *suffix, const char *fix) {
    RdcLexed *out = l->out;
    if (out->error_count == l->error_cap) {
        void *p = grow(out->errors, &l->error_cap, sizeof *out->errors);
        if (!p) return false;
        out->errors = p;
    }
    size_t before = strlen(prefix), after = strlen(suffix);
    if (text.len > SIZE_MAX - before - after - 1) return false;
    size_t len = before + text.len + after;
    char *msg = malloc(len + 1);
    if (!msg) return false;
    memcpy(msg, prefix, before);
    memcpy(msg + before, text.data, text.len);
    memcpy(msg + before + text.len, suffix, after + 1);
    out->errors[out->error_count++] = (RdcLexError){{start, l->pos}, code, msg, len, fix};
    return true;
}

static bool error(Lexer *l, RdcPosition start, const char *code, const char *msg, const char *fix) {
    return error_text(l, start, code, msg, (RdcText){"", 0}, "", fix);
}

static bool digit(int c) {
    return c >= '0' && c <= '9';
}

static bool ident_start(int c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static bool ident_part(int c) {
    return ident_start(c) || digit(c);
}

static bool identifier(Lexer *l, RdcPosition start) {
    static const struct {
        const char *name;
        RdcTokenKind kind;
    } keywords[] = {
        {"let", RDC_LET}, {"var", RDC_VAR}, {"fn", RDC_FN}, {"struct", RDC_STRUCT},
        {"enum", RDC_ENUM}, {"match", RDC_MATCH}, {"for", RDC_FOR}, {"in", RDC_IN},
        {"where", RDC_WHERE}, {"if", RDC_IF}, {"else", RDC_ELSE}, {"while", RDC_WHILE},
        {"break", RDC_BREAK}, {"continue", RDC_CONTINUE}, {"return", RDC_RETURN},
        {"true", RDC_TRUE}, {"false", RDC_FALSE}
    };
    size_t at = l->byte;
    do {
        advance(l);
    } while (ident_part(peek(l, 0)));
    RdcText name = {l->source + at, l->byte - at};
    for (size_t i = 0; i < sizeof keywords / sizeof keywords[0]; i++) {
        const char *word = keywords[i].name;
        if (word[0] == name.data[0] && strlen(word) == name.len &&
            memcmp(word, name.data, name.len) == 0) {
            return emit(l, start, keywords[i].kind) != NULL;
        }
    }
    RdcToken *token = emit(l, start, RDC_IDENT);
    if (!token) return false;
    token->as.text = name;
    return true;
}

/* Decoding never expands a literal. Float spellings share this buffer
 * with decoded strings. Each float also uses the following byte for NUL.
 * An adjacent string leaves its opening quote's byte free for that NUL. */
static char *literal_space(Lexer *l, size_t at) {
    if (!l->out->storage) l->out->storage = malloc(l->len + 1);
    return l->out->storage ? l->out->storage + at : NULL;
}

static bool number(Lexer *l, RdcPosition start) {
    size_t at = l->byte;
    int64_t value = 0;
    bool overflow = false;
    while (digit(peek(l, 0))) {
        int d = peek(l, 0) - '0';
        if (value > (INT64_MAX - d) / 10) overflow = true;
        else value = value * 10 + d;
        advance(l);
    }
    RdcText raw = {l->source + at, l->byte - at};

    if (peek(l, 0) == '.' && peek(l, 1) != '.') {
        advance(l);
        if (!digit(peek(l, 0))) {
            return error(l, start, "E0004", "float literals need digits after the decimal point",
                         "write `1.0` instead of `1.`");
        }
        while (digit(peek(l, 0))) advance(l);
        raw.len = l->byte - at;
        char *buf = literal_space(l, at);
        if (!buf) return false;
        memcpy(buf, raw.data, raw.len);
        buf[raw.len] = '\0';
        char *end;
        double v = strtod(buf, &end);
        if (end != buf + raw.len) {
            return error_text(l, start, "E0004", "invalid float literal `", raw, "`",
                              "write a float like `1.0` or `0.5`");
        }
        RdcToken *token = emit(l, start, RDC_FLOAT);
        if (!token) return false;
        token->as.floating = v;
        token->as.spelling = buf;
        return true;
    }

    /* Only the one-letter suffixes require an identifier boundary. */
    RdcDurationUnit unit;
    int c = peek(l, 0), next = peek(l, 1);
    if (c == 'm' && next == 's') {
        unit = RDC_MS;
        advance(l);
        advance(l);
    } else if ((c == 's' || c == 'm' || c == 'h') && !ident_part(next)) {
        unit = c == 's' ? RDC_S : c == 'm' ? RDC_M : RDC_H;
        advance(l);
    } else {
        if (overflow) {
            return error_text(l, start, "E0004", "integer literal `", raw, "` does not fit in i64",
                              "use a smaller integer that fits in i64");
        }
        RdcToken *token = emit(l, start, RDC_INT);
        if (!token) return false;
        token->as.integer = value;
        return true;
    }
    if (overflow) {
        return error_text(l, start, "E0004", "invalid duration literal `", raw, "`",
                          "write a duration like `5s` or `200ms`");
    }
    static const int64_t scale[] = {1, 1000, 60000, 3600000};
    if (value > INT64_MAX / scale[unit]) {
        return error(l, start, "E0005", "duration literal is too large", "use a smaller duration");
    }
    RdcToken *token = emit(l, start, RDC_DURATION);
    if (!token) return false;
    token->as.duration.amount = value;
    token->as.duration.unit = unit;
    return true;
}

static bool string_literal(Lexer *l, RdcPosition start) {
    advance(l); /* opening quote */
    char *buf = literal_space(l, l->byte);
    if (!buf) return false;
    size_t used = 0, depth = 0;
    while (l->byte < l->len) {
        if (!depth && consume(l, '"')) {
            RdcToken *token = emit(l, start, RDC_STR);
            if (!token) return false;
            token->as.text = (RdcText){buf, used};
            return true;
        }
        if (peek(l, 0) == '\n') {
            return error(l, start, "E0006", "unterminated string literal",
                         "close the string with `\"` before the end of the line");
        }
        if (consume(l, '\\')) {
            int c = peek(l, 0);
            if (c < 0) break;
            switch (c) {
                case '\\': case '"': break;
                case 'n': c = '\n'; break;
                case 'r': c = '\r'; break;
                case 't': c = '\t'; break;
                case '{': c = 1; break; /* escaped braces stay out of interpolation */
                case '}': c = 2; break;
                default: {
                    /* The reference marks a zero-width error before the bad escape
                     * and keeps the escaped scalar in the recovered string. */
                    RdcText bad = {l->source + l->byte, scalar_width(c)};
                    if (!error_text(l, l->pos, "E0007", "unknown string escape `\\", bad, "`",
                                    "use one of \\\\ \\\" \\n \\t \\r \\{ \\}")) return false;
                    memcpy(buf + used, bad.data, bad.len);
                    used += bad.len;
                    advance(l);
                    continue;
                }
            }
            buf[used++] = (char)c;
            advance(l);
            continue;
        }
        if (peek(l, 0) == '{') depth++;
        else if (depth && peek(l, 0) == '}') depth--;
        size_t at = l->byte;
        advance(l);
        memcpy(buf + used, l->source + at, l->byte - at);
        used += l->byte - at;
    }
    return error(l, start, "E0006", "unterminated string literal", "close the string with `\"`");
}

static bool lex_one(Lexer *l) {
    RdcPosition start = l->pos;
    int c = peek(l, 0);
    if (ident_start(c)) return identifier(l, start);
    if (digit(c)) return number(l, start);
    if (c == '"') return string_literal(l, start);

    size_t at = l->byte;
    advance(l);
    RdcTokenKind kind;
    switch (c) {
        case '\n': kind = RDC_NEWLINE; break;
        case '(': kind = RDC_LPAREN; break;
        case ')': kind = RDC_RPAREN; break;
        case '{': kind = RDC_LBRACE; break;
        case '}': kind = RDC_RBRACE; break;
        case '[': kind = RDC_LBRACKET; break;
        case ']': kind = RDC_RBRACKET; break;
        case ',': kind = RDC_COMMA; break;
        case ':': kind = RDC_COLON; break;
        case '?': kind = RDC_QUESTION; break;
        case '+': kind = RDC_PLUS; break;
        case '*': kind = RDC_STAR; break;
        case '/': kind = RDC_SLASH; break;
        case '%': kind = RDC_PERCENT; break;
        case '.': kind = consume(l, '.') ? RDC_DOTDOT : RDC_DOT; break;
        case '-': kind = consume(l, '>') ? RDC_ARROW : RDC_MINUS; break;
        case '!': kind = consume(l, '=') ? RDC_BANGEQ : RDC_BANG; break;
        case '=': kind = consume(l, '=') ? RDC_EQEQ : RDC_EQ; break;
        case '<': kind = consume(l, '=') ? RDC_LTEQ : RDC_LT; break;
        case '>': kind = consume(l, '=') ? RDC_GTEQ : RDC_GT; break;
        case '&':
            if (!consume(l, '&')) {
                return error(l, start, "E0002", "unexpected `&`", "use `&&` for logical and");
            }
            kind = RDC_AMPAMP;
            break;
        case '|':
            if (!consume(l, '|')) {
                return error(l, start, "E0002", "unexpected `|`",
                             "use `||` for logical or; closures are not in Rodeo");
            }
            kind = RDC_PIPEPIPE;
            break;
        case ';':
            return error(l, start, "E0003", "semicolons are not used in Rodeo", "delete the `;`");
        default:
            return error_text(l, start, "E0001", "unexpected character `",
                              (RdcText){l->source + at, l->byte - at}, "`",
                              "delete this character or replace it with a valid Rodeo token");
    }
    return emit(l, start, kind) != NULL;
}

RdcLexStatus rdc_lex(const char *source, size_t len, RdcLexed *out) {
    *out = (RdcLexed){0};
    if (len == SIZE_MAX) return RDC_LEX_NO_MEMORY; /* next position and storage terminator */
    if (!valid_utf8(source, len)) return RDC_LEX_INVALID_UTF8;
    Lexer l = {.source = source, .len = len, .pos = {0, 1, 1}, .out = out};
    while (l.byte < len) {
        int c = peek(&l, 0);
        if (c == ' ' || c == '\t' || c == '\r') {
            advance(&l);
        } else if (c == '/' && peek(&l, 1) == '/') {
            while (l.byte < len && peek(&l, 0) != '\n') advance(&l);
        } else if (!lex_one(&l)) {
            goto failed;
        }
    }
    if (emit(&l, l.pos, RDC_EOF)) return RDC_LEX_OK;
failed:
    rdc_lex_free(out);
    return RDC_LEX_NO_MEMORY;
}

void rdc_lex_free(RdcLexed *out) {
    for (size_t i = 0; i < out->error_count; i++) free(out->errors[i].message);
    free(out->tokens);
    free(out->errors);
    free(out->storage);
    *out = (RdcLexed){0};
}
