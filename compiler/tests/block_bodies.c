/* Extract one file's function bodies in source order for block-dump. Match
 * c_expr/block.rs, which slices by scalar offsets before re-lexing each body. */
#include "../program.h"

#include <stdio.h>
#include <string.h>

/* The lexer has already validated the entire UTF-8 source. Spans are ordered. */
static size_t advance(const char *src, size_t len, size_t byte, size_t count) {
    while (count && byte < len) {
        do {
            ++byte;
        } while (byte < len && ((unsigned char)src[byte] & 0xc0) == 0x80);
        --count;
    }
    return count ? SIZE_MAX : byte;
}

static int extract(const RdcItem *items, const char *src, size_t len) {
    size_t byte = 0, offset = 0, index = 0;
    for (const RdcItem *it = items; it; it = it->next) {
        if (it->kind != RDC_ITEM_FN) continue;
        RdcSpan span = rdc_range_span(it->as.function.body->range);
        size_t start = span.start.offset, end = span.end.offset;
        if (start < offset || end <= start) return 1;
        size_t first = advance(src, len, byte, start - offset);
        byte = advance(src, len, first, end - start);
        if (first >= byte || byte > len || src[first] != '{' || src[byte - 1] != '}') return 1;
        offset = end;

        char name[40];
        int n = snprintf(name, sizeof name, "%020zu.body", index++);
        if (n < 0 || (size_t)n >= sizeof name) return 1;
        FILE *out = fopen(name, "wbx");
        if (!out) return 1;
        size_t written = fwrite(src + first, 1, byte - first, out);
        if (fclose(out) || written != byte - first) return 1;
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc != 2) return 1;
    size_t len = strlen(argv[1]);
    RdcLexed lexed;
    if (rdc_lex(argv[1], len, &lexed) != RDC_LEX_OK) return 1;
    RdcParsedProgram parsed;
    int status = 1;
    if (!lexed.error_count && rdc_parse_program(&lexed, &parsed) == RDC_PARSE_OK) {
        if (!parsed.errors) status = extract(parsed.items, argv[1], len);
        rdc_program_free(&parsed);
    }
    rdc_lex_free(&lexed);
    return status;
}
