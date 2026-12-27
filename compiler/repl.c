#include "repl.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

static const char help[] =
    "REPL commands:\n"
    "  :help           show this help\n"
    "  :type <expr>    print the type of an expression\n"
    "  :defs           list session definitions and bindings\n"
    "  :reset          clear the session\n"
    "  :load <file>    load definitions and run `main` from a .rodeo file\n"
    "  :save <file>    write the session as a runnable .rodeo program\n"
    "  :quit           exit\n";

static RdcText drop(RdcText s, size_t n) {
    return (RdcText){s.data + n, s.len - n};
}

/* Consume one UTF-8 scalar. Rust's stdin.lines() rejects an invalid line
 * before handing any part of it to the REPL. */
static uint32_t take(RdcText *s) {
    const unsigned char *p = (const unsigned char *)s->data;
    uint32_t c = p[0];
    size_t n = c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
    if (n > s->len || (c >= 0x80 && c < 0xc2) || c > 0xf4) return UINT32_MAX;
    if (n > 1) c &= 0x7fu >> n;
    for (size_t i = 1; i < n; ++i) {
        if ((p[i] & 0xc0) != 0x80) return UINT32_MAX;
        c = (c << 6) | (p[i] & 0x3f);
    }
    if ((n == 3 && c < 0x800) || (n == 4 && c < 0x10000) ||
        (c >= 0xd800 && c <= 0xdfff) || c > 0x10ffff) return UINT32_MAX;
    *s = drop(*s, n);
    return c;
}

static bool valid(RdcText s) {
    while (s.len) if (take(&s) == UINT32_MAX) return false;
    return true;
}

/* char::is_whitespace, independent of the process locale. */
static bool space(uint32_t c) {
    return (c >= 9 && c <= 13) || c == 32 || c == 0x85 || c == 0xa0 ||
           c == 0x1680 || (c >= 0x2000 && c <= 0x200a) || c == 0x2028 ||
           c == 0x2029 || c == 0x202f || c == 0x205f || c == 0x3000;
}

static RdcText trim(RdcText s) {
    RdcText result = {s.data, 0};
    while (s.len) {
        const char *start = s.data;
        if (!space(take(&s))) {
            if (!result.len) result.data = start;
            result.len = (size_t)(s.data - result.data);
        }
    }
    return result;
}

static bool equals(RdcText s, const char *name) {
    return s.len == strlen(name) && memcmp(s.data, name, s.len) == 0;
}

/* parser::repl_needs_more checks the raw suffix even inside a comment.
 * All the longer operators end in one of the single-character suffixes. */
static bool needs_more(RdcText s) {
    ptrdiff_t paren = 0, brace = 0, bracket = 0;
    for (size_t i = 0; i < s.len; ++i) {
        switch (s.data[i]) {
        case '/':
            if (i + 1 < s.len && s.data[i + 1] == '/')
                while (i < s.len && s.data[i] != '\n') ++i;
            break;
        case '"':
            while (++i < s.len) {
                if (s.data[i] == '\\' && i + 1 < s.len) ++i;
                else if (s.data[i] == '"') break;
            }
            break;
        case '(': ++paren; break;
        case ')': --paren; break;
        case '{': ++brace; break;
        case '}': --brace; break;
        case '[': ++bracket; break;
        case ']': --bracket; break;
        }
    }
    if (paren > 0 || brace > 0 || bracket > 0) return true;
    return s.len && s.data[s.len - 1] && strchr("+-*/%=<>!&|,.:", s.data[s.len - 1]);
}

/* Match the reference's small input envelope, including its permissive
 * escapes and first literal "input" key. Decode into the consumed buffer. */
static bool envelope(char *buffer, RdcText s, RdcText *decoded) {
    while (s.len >= 7 && memcmp(s.data, "\"input\"", 7)) s = drop(s, 1);
    if (s.len < 7) return false;
    s = trim(drop(s, 7));
    if (!s.len || *s.data != ':') return false;
    s = trim(drop(s, 1));
    if (!s.len || *s.data != '"') return false;
    size_t n = 0;
    for (size_t i = 1; i < s.len; ++i) {
        char c = s.data[i];
        if (c == '"') {
            *decoded = (RdcText){buffer, n};
            return true;
        }
        if (c == '\\') {
            if (++i == s.len) return false;
            c = s.data[i];
            if (c == 'n') c = '\n';
            else if (c == 'r') c = '\r';
            else if (c == 't') c = '\t';
        }
        buffer[n++] = c;
    }
    return false;
}

static void json_content(FILE *out, RdcText s) {
    while (s.len) {
        const char *start = s.data;
        uint32_t c = take(&s);
        if (c == '"' || c == '\\') fprintf(out, "\\%c", (int)c);
        else if (c == '\n') fputs("\\n", out);
        else if (c == '\r') fputs("\\r", out);
        else if (c == '\t') fputs("\\t", out);
        else if (c < 32 || (c >= 127 && c <= 159)) fprintf(out, "\\u%04x", (unsigned)c);
        else fwrite(start, 1, (size_t)(s.data - start), out);
    }
}

static void acknowledge(FILE *out) {
    fputs("{\"ok\":true,\"value\":null,\"type\":null,\"stdout\":\"\",\"diagnostics\":[]}\n", out);
}

static RdcReplStatus request(const RdcRepl *r, RdcReplAction action, RdcText arg) {
    return r->request ? r->request(r, action, arg) : RDC_REPL_UNAVAILABLE;
}

static RdcReplStatus dispatch(const RdcRepl *r, char *buffer, size_t len, bool *quit) {
    FILE *out = r->out;
    bool json = r->mode == RDC_REPL_JSON;
    RdcText input = {buffer, len}, text = trim(input);
    if (!text.len) return RDC_REPL_OK;
    if (json && *text.data == '{') {
        if (!envelope(buffer, text, &input)) {
            fputs("{\"ok\":false,\"value\":null,\"type\":null,\"stdout\":\"\",\"diagnostics\":["
                  "{\"code\":\"E0504\",\"severity\":\"error\",\"message\":\"JSON input needs an `input` string field\","
                  "\"fix\":\"send one Rodeo input per line, or a JSON object with an input field\"}]}\n", out);
            return RDC_REPL_OK;
        }
        text = trim(input);
    }
    if (!text.len || *text.data != ':') return request(r, RDC_REPL_EVAL, input);

    RdcText rest = drop(text, 1), name = {rest.data, 0};
    while (rest.len && !space(take(&rest))) name.len = (size_t)(rest.data - name.data);
    RdcText arg = trim(rest);
    if (equals(name, "quit") || equals(name, "exit")) {
        *quit = true;
        if (json && !equals(text, ":quit")) acknowledge(out);
    } else if (equals(name, "help")) {
        if (json) {
            fputs("{\"ok\":true,\"value\":\"", out);
            json_content(out, (RdcText){help, sizeof help - 2});
            fputs("\",\"type\":\"str\",\"stdout\":\"\",\"diagnostics\":[]}\n", out);
        } else fputs(help, out);
    } else if (equals(name, "reset")) {
        RdcReplStatus status = request(r, RDC_REPL_RESET, (RdcText){0});
        if (json && status == RDC_REPL_OK) acknowledge(out);
        return status;
    } else if (equals(name, "defs")) {
        return request(r, RDC_REPL_DEFS, (RdcText){0});
    } else if (equals(name, "type")) {
        if (json || arg.len) return request(r, RDC_REPL_TYPE, arg);
        fputs("error: `:type` needs an expression\nfix: :type 1 + 2\n", r->err);
    } else if (equals(name, "load")) {
        if (json || arg.len) return request(r, RDC_REPL_LOAD, arg);
        fputs("error: `:load` needs a path\nfix: :load script.rodeo\n", r->err);
    } else if (equals(name, "save")) {
        if (json || arg.len) return request(r, RDC_REPL_SAVE, arg);
        fputs("error: `:save` needs a path\nfix: :save session.rodeo\n", r->err);
    } else if (json) {
        fputs("{\"ok\":false,\"value\":null,\"type\":null,\"stdout\":\"\",\"diagnostics\":["
              "{\"code\":\"E0506\",\"severity\":\"error\",\"message\":\"unknown command `:", out);
        json_content(out, name);
        fputs("`\",\"fix\":\"type `:help`\"}]}\n", out);
    } else {
        fputs("error: unknown command `:", r->err);
        fwrite(name.data, 1, name.len, r->err);
        fputs("`\nfix: type `:help`\n", r->err);
    }
    return RDC_REPL_OK;
}

typedef struct {
    char *data;
    size_t len, cap;
} Pending;

static bool append(Pending *p, char c) {
    if (p->len == p->cap) {
        if (p->cap > PTRDIFF_MAX / 2) return false;
        size_t next = p->cap ? p->cap * 2 : 256;
        char *data = realloc(p->data, next);
        if (!data) return false;
        p->data = data;
        p->cap = next;
    }
    p->data[p->len++] = c;
    return true;
}

static bool flush(FILE *stream) {
    return fflush(stream) == 0 && !ferror(stream);
}

static RdcReplStatus stream_line(FILE *in, Pending *p, RdcEditEvent *event) {
    size_t start = p->len;
    int c;
    while ((c = fgetc(in)) != EOF && c != '\n') {
        if (!append(p, (char)c)) return RDC_REPL_NO_MEMORY;
    }
    if (ferror(in)) return RDC_REPL_IO_ERROR;
    if (c == EOF && p->len == start) *event = RDC_EDIT_EOF;
    if (c == '\n' && p->len > start && p->data[p->len - 1] == '\r') --p->len;
    return RDC_REPL_OK;
}

static RdcReplStatus loop(FILE *in, const RdcRepl *r, RdcReadLine read_line, void *editor) {
    Pending p = {0};
    RdcReplStatus status = RDC_REPL_OK;
    bool quit = false;
    while (!quit && status == RDC_REPL_OK) {
        const char *prompt = p.len ? "...... " : "saddle> ";
        size_t start = p.len;
        RdcEditEvent event = RDC_EDIT_LINE;
        if (read_line) {
            RdcText text = {0};
            status = read_line(editor, prompt, &event, &text);
            if (status != RDC_REPL_OK || event == RDC_EDIT_EOF) break;
            if (event == RDC_EDIT_INTERRUPT) {
                p.len = 0;
                continue;
            }
            for (size_t i = 0; i < text.len; ++i) {
                if (!append(&p, text.data[i])) {
                    status = RDC_REPL_NO_MEMORY;
                    break;
                }
            }
        } else {
            if (r->mode == RDC_REPL_PROMPTS) {
                fputs(prompt, r->out);
                if (!flush(r->out)) {
                    status = RDC_REPL_IO_ERROR;
                    break;
                }
            }
            status = stream_line(in, &p, &event);
        }
        if (status != RDC_REPL_OK || event == RDC_EDIT_EOF) break;
        RdcText line = {p.data ? p.data + start : "", p.len - start};
        if (!valid(line)) break;
        if (r->mode == RDC_REPL_PROMPTS && r->history) r->history(r->context, line);

        if (r->mode != RDC_REPL_JSON && needs_more(trim((RdcText){p.data, p.len}))) {
            if (!append(&p, '\n')) status = RDC_REPL_NO_MEMORY;
            continue;
        }
        status = dispatch(r, p.data, p.len, &quit);
        p.len = 0;
        bool ok = flush(r->out);
        if (!flush(r->err) || !ok) status = RDC_REPL_IO_ERROR;
    }
    free(p.data);
    return status;
}

RdcReplStatus rdc_repl_run(FILE *in, const RdcRepl *r) {
    return loop(in, r, NULL, NULL);
}

RdcReplStatus rdc_repl_edit(const RdcRepl *r, RdcReadLine read_line, void *editor) {
    if (!read_line || r->mode != RDC_REPL_PROMPTS) return RDC_REPL_UNAVAILABLE;
    return loop(NULL, r, read_line, editor);
}
