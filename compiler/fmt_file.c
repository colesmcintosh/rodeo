#include "fmt_file.h"

#include "fmt.h"
#include "syntax.h"

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static int read_error(FILE *errors, const char *path, const char *message) {
    fprintf(errors, "error: cannot read `%s`: %s\nfix: pass a readable .rodeo file\n",
            path, message);
    return 1;
}

static int io_error(FILE *errors, const char *path, int writing, int code) {
    fprintf(errors, "error: cannot %s `%s`: ", writing ? "write" : "read", path);
    if (code) fprintf(errors, "%s (os error %d)\n", strerror(code), code);
    else fputs("I/O error\n", errors);
    if (!writing) fputs("fix: pass a readable .rodeo file\n", errors);
    return 1;
}

static int format_error(FILE *errors, const char *path, const char *message) {
    fprintf(errors, "error: cannot format `%s`: %s\n", path, message);
    return 1;
}

/* Do not require a seekable input or rely on a reported file size. */
static int read_source(FILE *errors, const char *path, char **source, size_t *len) {
    errno = 0;
    FILE *in = fopen(path, "rb");
    if (!in) return io_error(errors, path, 0, errno);

    size_t cap = 8192, used = 0;
    int status = 0;
    for (;;) {
        char *p = cap ? realloc(*source, cap) : NULL;
        if (!p) {
            status = read_error(errors, path, "out of memory");
            break;
        }
        *source = p;
        errno = 0;
        used += fread(p + used, 1, cap - used, in);
        int code = errno;
        if (ferror(in)) {
            status = io_error(errors, path, 0, code);
            break;
        }
        if (feof(in)) break;
        cap = cap > SIZE_MAX / 2 ? 0 : cap * 2;
    }
    fclose(in);
    *len = used;
    return status;
}

static int format(FILE *errors, const char *path, RdcText source, RdcFormatted *out) {
    RdcSyntax syntax;
    RdcSyntaxStatus status = rdc_parse_syntax((RdcText){path, strlen(path)}, source, &syntax);
    if (status == RDC_SYNTAX_INVALID_UTF8)
        return read_error(errors, path, "stream did not contain valid UTF-8");
    if (status != RDC_SYNTAX_OK)
        return format_error(errors, path, status == RDC_SYNTAX_NO_MEMORY
                            ? "out of memory" : "invalid parser input");

    int result = 0;
    if (syntax.diagnostics.count) {
        RdcRendered text;
        RdcDiagStatus diag = rdc_render_human(syntax.diagnostics.items,
                                             syntax.diagnostics.count, &text);
        if (diag == RDC_DIAG_OK) {
            fwrite(text.data, 1, text.len, errors);
            free(text.data);
        } else {
            format_error(errors, path, diag == RDC_DIAG_NO_MEMORY
                         ? "out of memory" : "invalid diagnostic");
        }
        result = 1;
    } else {
        RdcFmtStatus fmt = rdc_format_program(&syntax.lexed, &syntax.program, out);
        if (fmt != RDC_FMT_OK)
            result = format_error(errors, path, fmt == RDC_FMT_NO_MEMORY
                                  ? "out of memory" : "formatting failed");
    }
    rdc_syntax_free(&syntax);
    return result;
}

static int write_file(FILE *errors, const char *path, RdcFormatted text) {
    errno = 0;
    FILE *out = fopen(path, "wb");
    if (!out) return io_error(errors, path, 1, errno);
    errno = 0;
    if (fwrite(text.data, 1, text.len, out) != text.len || ferror(out)) {
        int code = errno;
        fclose(out);
        return io_error(errors, path, 1, code);
    }
    errno = 0;
    if (fclose(out)) return io_error(errors, path, 1, errno);
    return 0;
}

int rdc_fmt_file(const char *path, FILE *errors) {
    if (!path || !errors) return 1;
    char *source = NULL;
    size_t len = 0;
    RdcFormatted text = {0};
    int status = read_source(errors, path, &source, &len);
    if (!status) status = format(errors, path, (RdcText){source, len}, &text);
    free(source);
    if (!status) status = write_file(errors, path, text);
    rdc_formatted_free(&text);
    return status;
}
