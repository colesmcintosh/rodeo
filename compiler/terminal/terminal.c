#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE 1 /* Expose terminal ioctls alongside X/Open declarations. */
#endif
#define _XOPEN_SOURCE 700
#include "terminal.h"

#include <errno.h>
#include <locale.h>
#ifdef __APPLE__
#include <xlocale.h>
#endif
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>
#include <wchar.h>

#define ESC "\033"
#define CSI ESC "["
#define PASTE_ON CSI "?2004h"
#define PASTE_OFF CSI "?2004l"

/* The CLI owns the terminal only for the duration of a single readline.
 * Signal handlers flag cancellation. Restore before re-delivering signals
 * with the caller's original actions and mask. */
static volatile sig_atomic_t caught;
static const int signals[] = {
    SIGHUP, SIGINT, SIGQUIT, SIGTERM, SIGPIPE, SIGALRM, SIGUSR1, SIGUSR2,
    SIGTSTP, SIGTTIN, SIGTTOU, SIGXCPU, SIGXFSZ, SIGABRT, SIGVTALRM, SIGPROF
};
enum { SIGNALS = sizeof signals / sizeof signals[0] };

typedef struct {
    struct termios saved;
    struct sigaction previous[SIGNALS];
    sigset_t blocked, mask;
    size_t installed;
    bool raw;
} Guard;

static void interrupt(int sig) {
    if (!caught) caught = sig;
}

static bool foreground(void) {
    struct stat in, out;
    return isatty(STDIN_FILENO) && isatty(STDOUT_FILENO) &&
           fstat(STDIN_FILENO, &in) == 0 && fstat(STDOUT_FILENO, &out) == 0 &&
           in.st_rdev == out.st_rdev && tcgetpgrp(STDIN_FILENO) == getpgrp();
}

static bool attributes(const struct termios *t) {
    int rc;
    do rc = tcsetattr(STDIN_FILENO, TCSANOW, t); while (rc < 0 && errno == EINTR);
    return rc == 0;
}

static bool restore(Guard *g) {
    bool ok = sigprocmask(SIG_BLOCK, &g->blocked, NULL) == 0;
    if (g->raw && !attributes(&g->saved)) ok = false;
    while (g->installed) {
        size_t i = --g->installed;
        if (sigaction(signals[i], &g->previous[i], NULL) < 0) ok = false;
    }
    int sig = caught;
    caught = 0;
    if (sigprocmask(SIG_SETMASK, &g->mask, NULL) < 0) ok = false;
    if (sig) {
        raise(sig);
        return false;
    }
    return ok;
}

static bool enter(Guard *g) {
    if (!foreground() || tcgetattr(STDIN_FILENO, &g->saved) < 0) return false;
    sigemptyset(&g->blocked);
    for (size_t i = 0; i < SIGNALS; ++i) sigaddset(&g->blocked, signals[i]);
    if (sigprocmask(SIG_BLOCK, &g->blocked, &g->mask) < 0) return false;
    struct sigaction action = {.sa_handler = interrupt, .sa_mask = g->blocked};
    for (size_t i = 0; i < SIGNALS; ++i) {
        if (sigaction(signals[i], NULL, &g->previous[i]) < 0) goto fail;
        if (g->previous[i].sa_handler != SIG_IGN && sigaction(signals[i], &action, NULL) < 0)
            goto fail;
        ++g->installed;
    }

    struct termios t = g->saved;
    t.c_iflag &= ~(tcflag_t)(BRKINT | ICRNL | INLCR | IGNCR | INPCK | ISTRIP | IXON | PARMRK);
    t.c_lflag &= ~(tcflag_t)(ECHO | ICANON | IEXTEN | ISIG | ECHONL);
    t.c_cc[VMIN] = 1;
    t.c_cc[VTIME] = 0;
    g->raw = true;
    if (!attributes(&t)) goto fail;
    if (sigprocmask(SIG_SETMASK, &g->mask, NULL) == 0) return true;
fail:
    restore(g);
    return false;
}

/* Bound the wait even when a signal arrives just before poll. */
static bool ready(int fd, short events) {
    struct pollfd p = {.fd = fd, .events = events};
    while (!caught) {
        int n = poll(&p, 1, 250);
        if (n > 0) return (p.revents & events) != 0 && !caught;
        if (n < 0 && errno != EINTR) break;
    }
    return false;
}

static int byte(void) {
    unsigned char c;
    while (ready(STDIN_FILENO, POLLIN)) {
        ssize_t n = read(STDIN_FILENO, &c, 1);
        if (n == 1) return c;
        if (n == 0 || errno != EINTR) break;
    }
    return -1;
}

static bool send_bytes(const char *p, size_t len) {
    while (len) {
        if (!ready(STDOUT_FILENO, POLLOUT)) return false;
        ssize_t n = write(STDOUT_FILENO, p, len > 256 ? 256 : len);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        p += n;
        len -= (size_t)n;
    }
    return true;
}

static bool send_text(const char *s) {
    return send_bytes(s, strlen(s));
}

typedef struct {
    char *data;
    size_t len, cap, pos;
} Line;

enum { HISTORY = 100 };
typedef struct {
    Line entries[HISTORY], line, draft;
    size_t count, index;
    const char *prompt;
    size_t columns;
    bool clipped;
    locale_t locale;
} Editor;

static bool insert(Line *l, const char *s, size_t n) {
    if (!n) return true;
    if (n > PTRDIFF_MAX - l->len) return false;
    if (l->len + n > l->cap) {
        size_t cap = l->cap ? l->cap : 128;
        while (cap < l->len + n) {
            if (cap > PTRDIFF_MAX / 2) return false;
            cap *= 2;
        }
        char *p = realloc(l->data, cap);
        if (!p) return false;
        l->data = p;
        l->cap = cap;
    }
    memmove(l->data + l->pos + n, l->data + l->pos, l->len - l->pos);
    memcpy(l->data + l->pos, s, n);
    l->pos += n;
    l->len += n;
    return true;
}

static void erase(Line *l, size_t start, size_t end) {
    if (start == end) return;
    memmove(l->data + start, l->data + end, l->len - end);
    l->len -= end - start;
    l->pos = start;
}

/* Keep physical lines, skip empty and consecutive duplicates. A temporary
 * draft survives up/down navigation and is never inserted into history. */
static bool remember(Editor *e) {
    Line *l = &e->line;
    if (!l->len) return true;
    if (e->count) {
        Line *last = &e->entries[e->count - 1];
        if (last->len == l->len && !memcmp(last->data, l->data, l->len)) return true;
    }
    Line copy = {0};
    if (!insert(&copy, l->data, l->len)) return false;
    if (e->count == HISTORY) {
        free(e->entries[0].data);
        memmove(e->entries, e->entries + 1, --e->count * sizeof copy);
    }
    e->entries[e->count++] = copy;
    return true;
}

static bool recall(Editor *e, bool up) {
    if (e->index == e->count) {
        e->draft.len = e->draft.pos = 0;
        if (!insert(&e->draft, e->line.data, e->line.len)) return false;
        e->draft.pos = e->line.pos;
    }
    if (up) --e->index;
    else ++e->index;
    Line *src = e->index == e->count ? &e->draft : &e->entries[e->index];
    e->line.len = e->line.pos = 0;
    if (!insert(&e->line, src->data, src->len)) return false;
    e->line.pos = src->pos;
    return true;
}

/* Lines contain validated, printable UTF-8. Group zero-width marks with
 * their base for movement and deletion. */
static size_t width(const Line *l, size_t pos) {
    mbstate_t state = {0};
    wchar_t c;
    if (mbrtowc(&c, l->data + pos, l->len - pos, &state) > 4) return 1;
    int w = wcwidth(c);
    return w < 0 ? 1 : (size_t)w;
}

static size_t next(const Line *l, size_t pos) {
    while (pos < l->len) {
        ++pos;
        if (pos == l->len || (((unsigned char)l->data[pos] & 0xc0) != 0x80 && width(l, pos))) break;
    }
    return pos;
}

static size_t previous(const Line *l, size_t pos) {
    while (pos) {
        --pos;
        if (((unsigned char)l->data[pos] & 0xc0) != 0x80 && width(l, pos)) break;
    }
    return pos;
}

static void reverse_bytes(char *data, size_t start, size_t end) {
    while (start < end) {
        char tmp = data[start];
        data[start] = data[--end];
        data[end] = tmp;
        ++start;
    }
}

/* Ctrl-T exchanges the two characters around the cursor, or the last
 * two at end of line. Use the same character boundaries as Backspace.
 * Three reversals rotate the byte ranges without a scratch allocation. */
static bool transpose(Line *l) {
    size_t middle = l->pos == l->len ? previous(l, l->pos) : l->pos;
    if (!middle) return false;
    size_t start = previous(l, middle);
    size_t end = next(l, middle);
    reverse_bytes(l->data, start, middle);
    reverse_bytes(l->data, middle, end);
    reverse_bytes(l->data, start, end);
    l->pos = end;
    return true;
}

static bool shift(size_t n, char direction) {
    if (!n) return true;
    char buf[32];
    if (n == 1) snprintf(buf, sizeof buf, CSI "%c", direction);
    else snprintf(buf, sizeof buf, CSI "%zu%c", n, direction);
    return send_text(buf);
}

static bool redraw(Editor *e) {
    Line *l = &e->line;
    struct winsize ws;
    size_t cols = ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col ? ws.ws_col : 80;
    size_t prefix = strlen(e->prompt);
    if (cols <= prefix + 2) return false;
    size_t room = cols - prefix - 1;
    size_t start = l->pos, end = l->pos, used = 0;
    while (start) {
        size_t pos = previous(l, start);
        size_t w = width(l, pos);
        if (used + w > room) break;
        used += w;
        start = pos;
    }
    size_t cursor = prefix + used;
    while (end < l->len && used + width(l, end) <= room) {
        used += width(l, end);
        end = next(l, end);
    }
    e->clipped = start != 0 || end != l->len;
    e->columns = room - used;
    return send_text("\r" CSI "K") && send_text(e->prompt) &&
           (end == start || send_bytes(l->data + start, end - start)) &&
           send_text("\r") && shift(cursor, 'C');
}

static bool move(Editor *e, size_t pos) {
    Line *l = &e->line;
    size_t old = l->pos;
    l->pos = pos;
    if (e->clipped) return redraw(e);
    size_t n = 0, end = old > pos ? old : pos;
    for (size_t i = old < pos ? old : pos; i < end; i = next(l, i))
        n += width(l, i);
    return shift(n, old < pos ? 'C' : 'D');
}

enum { DELETE_KEY = 256, PASTE, UNSUPPORTED };

/* Consume complete sequences, including unsupported CSI parameters. Never
 * reinterpret a bracketed paste as a stream of Enter or control keys. */
static int escape(void) {
    int c = byte();
    if (c < 0 || c == 3) return c;
    if (c == ']' || c == 'P' || c == '^' || c == '_') {
        int prev = 0;
        while ((c = byte()) >= 0) {
            if (c == 7 || (prev == 27 && c == '\\')) return UNSUPPORTED;
            if (c == 3) return c;
            prev = c;
        }
        return -1;
    }
    if (c != '[' && c != 'O') return UNSUPPORTED;
    bool csi = c == '[';
    char seq[8] = {0};
    size_t n = 0;
    do {
        c = byte();
        if (c < 0 || c == 3) return c;
        if (csi && !n && c == '[') {
            /* Linux console function keys use ESC [[ A through ESC [[ E. */
            return byte() < 0 ? -1 : UNSUPPORTED;
        }
        if (n < sizeof seq - 1) seq[n++] = (char)c;
    } while (c < 0x40 || c > 0x7e);
    if (!strcmp(seq, "A")) return 16;
    if (!strcmp(seq, "B")) return 14;
    if (!strcmp(seq, "C")) return 6;
    if (!strcmp(seq, "D")) return 2;
    if (!strcmp(seq, "H") || !strcmp(seq, "1~") || !strcmp(seq, "7~")) return 1;
    if (!strcmp(seq, "F") || !strcmp(seq, "4~") || !strcmp(seq, "8~")) return 5;
    if (!strcmp(seq, "3~")) return DELETE_KEY;
    if (!strcmp(seq, "200~")) return PASTE;
    return UNSUPPORTED;
}

static bool supported(wchar_t c, bool has_base) {
    int w = wcwidth(c);
    return w >= 0 && (w || has_base) && c != 0x200d;
}

/* Validate the whole paste before editing. In particular a pasted newline
 * must never submit a command or leak into the next prompt. */
static RdcReplStatus paste(Editor *e) {
    static const char end[] = CSI "201~";
    Line text = {0};
    RdcReplStatus status = RDC_REPL_IO_ERROR;
    for (;;) {
        int c = byte();
        if (c < 0) goto done;
        if (!insert(&text, (char[]){(char)c}, 1)) {
            status = RDC_REPL_NO_MEMORY;
            goto done;
        }
        if (text.len >= sizeof end - 1 &&
            !memcmp(text.data + text.len - (sizeof end - 1), end, sizeof end - 1)) break;
    }
    text.len -= sizeof end - 1;
    mbstate_t state = {0};
    for (size_t i = 0; i < text.len;) {
        wchar_t c;
        size_t n = mbrtowc(&c, text.data + i, text.len - i, &state);
        if (!n || n > 4 || !supported(c, i || e->line.pos)) {
            if (send_text("\a")) status = RDC_REPL_OK;
            goto done;
        }
        i += n;
    }
    if (!insert(&e->line, text.data, text.len)) status = RDC_REPL_NO_MEMORY;
    else if (redraw(e)) status = RDC_REPL_OK;
done:
    free(text.data);
    return status;
}

static RdcReplStatus printable(Editor *e, int key) {
    char bytes[4] = {(char)key};
    size_t n = 1;
    wchar_t c;
    mbstate_t state = {0};
    while (true) {
        size_t rc = mbrtowc(&c, bytes + n - 1, 1, &state);
        if (rc == (size_t)-1) return RDC_REPL_IO_ERROR;
        if (rc != (size_t)-2) break;
        if (n == sizeof bytes) return RDC_REPL_IO_ERROR;
        int b = byte();
        if (b < 0) return RDC_REPL_IO_ERROR;
        bytes[n++] = (char)b;
    }
    Line *l = &e->line;
    int w = wcwidth(c);
    if (!supported(c, l->pos))
        return send_text("\a") ? RDC_REPL_OK : RDC_REPL_IO_ERROR;
    bool echo = w > 0 && l->pos == l->len && !e->clipped && (size_t)w <= e->columns;
    if (!insert(l, bytes, n)) return RDC_REPL_NO_MEMORY;
    if (echo) e->columns -= (size_t)w;
    return (echo ? send_bytes(bytes, n) : redraw(e)) ? RDC_REPL_OK : RDC_REPL_IO_ERROR;
}

static RdcReplStatus edit(Editor *e, RdcEditEvent *event) {
    Line *l = &e->line;
    l->pos = l->len = 0;
    e->index = e->count;
    if (!send_text(PASTE_ON) || !redraw(e)) return RDC_REPL_IO_ERROR;
    for (;;) {
        int key = byte();
        if (key == 27) key = escape();
        if (key < 0) return RDC_REPL_IO_ERROR;
        if (key == '\r' || key == '\n' || key == 3 || (key == 4 && !l->len)) {
            if (!move(e, l->len)) return RDC_REPL_IO_ERROR;
            *event = key == 3 ? RDC_EDIT_INTERRUPT : key == 4 ? RDC_EDIT_EOF : RDC_EDIT_LINE;
            return RDC_REPL_OK;
        }
        switch (key) {
        case 1: case 2: case 5: case 6: { /* Home, left, End, right */
            size_t pos = key == 1 ? 0 : key == 2 ? previous(l, l->pos) :
                         key == 5 ? l->len : next(l, l->pos);
            if (!move(e, pos)) return RDC_REPL_IO_ERROR;
            continue;
        }
        case 16: case 14: /* previous / next history */
            if (key == 16 ? !e->index : e->index == e->count) continue;
            if (!recall(e, key == 16)) return RDC_REPL_NO_MEMORY;
            break;
        case 4: case DELETE_KEY:
            if (l->pos == l->len) continue;
            erase(l, l->pos, next(l, l->pos));
            break;
        case 8: case 127:
            if (!l->pos) continue;
            erase(l, previous(l, l->pos), l->pos);
            break;
        case 11: /* Ctrl-K */
            if (l->pos == l->len) continue;
            erase(l, l->pos, l->len);
            break;
        case 20: /* Ctrl-T */
            if (!transpose(l)) continue;
            break;
        case 21: /* Ctrl-U */
            if (!l->pos) continue;
            erase(l, 0, l->pos);
            break;
        case 23: { /* Ctrl-W */
            size_t pos = l->pos;
            while (pos && l->data[pos - 1] == ' ') --pos;
            while (pos && l->data[pos - 1] != ' ') pos = previous(l, pos);
            erase(l, pos, l->pos);
            break;
        }
        default:
            if (key < 32 || key == UNSUPPORTED) {
                if (!send_text("\a")) return RDC_REPL_IO_ERROR;
            } else {
                RdcReplStatus status = key == PASTE ? paste(e) : printable(e, key);
                if (status != RDC_REPL_OK) return status;
            }
            continue;
        }
        if (!redraw(e)) return RDC_REPL_IO_ERROR;
    }
}

static RdcReplStatus read_line(void *context, const char *prompt,
                               RdcEditEvent *event, RdcText *line) {
    Editor *e = context;
    e->prompt = prompt;
    Guard guard = {0};
    if (fflush(stdout) != 0 || !enter(&guard)) return RDC_REPL_IO_ERROR;
    locale_t saved = uselocale(e->locale);
    RdcReplStatus status = saved ? edit(e, event) : RDC_REPL_IO_ERROR;
    if (saved && !uselocale(saved)) status = RDC_REPL_IO_ERROR;
    /* Do not wait on a blocked output queue during signal cleanup. */
    if (!send_text(PASTE_OFF "\n")) {
        status = RDC_REPL_IO_ERROR;
        struct pollfd p = {.fd = STDOUT_FILENO, .events = POLLOUT};
        if (poll(&p, 1, 0) > 0 && (p.revents & POLLOUT)) {
            ssize_t ignored = write(STDOUT_FILENO, PASTE_OFF, sizeof PASTE_OFF - 1);
            (void)ignored;
        }
    }
    if (!restore(&guard)) return RDC_REPL_IO_ERROR;
    if (status == RDC_REPL_OK && *event == RDC_EDIT_LINE) {
        if (!remember(e)) return RDC_REPL_NO_MEMORY;
        *line = (RdcText){e->line.data, e->line.len};
    }
    return status;
}

RdcReplStatus rdc_repl_stdio(const RdcRepl *session) {
    RdcRepl r = *session;
    if (r.mode == RDC_REPL_JSON) return rdc_repl_run(stdin, &r);
    if (r.out != stdout || !foreground()) {
        r.mode = RDC_REPL_LINES;
        return rdc_repl_run(stdin, &r);
    }
    r.mode = RDC_REPL_PROMPTS;
    const char *term = getenv("TERM");
    if (term && (!strcmp(term, "dumb") || !strcmp(term, "cons25") || !strcmp(term, "emacs")))
        return rdc_repl_run(stdin, &r);

    Editor e = {0};
    e.locale = newlocale(LC_CTYPE_MASK, "C.UTF-8", (locale_t)0);
    if (!e.locale && errno != ENOMEM) e.locale = newlocale(LC_CTYPE_MASK, "en_US.UTF-8", (locale_t)0);
    if (!e.locale) return errno == ENOMEM ? RDC_REPL_NO_MEMORY : rdc_repl_run(stdin, &r);
    RdcReplStatus status = rdc_repl_edit(&r, read_line, &e);
    freelocale(e.locale);
    free(e.draft.data);
    free(e.line.data);
    for (size_t i = 0; i < e.count; ++i) free(e.entries[i].data);
    return status;
}
