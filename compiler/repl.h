#ifndef RODEO_COMPILER_REPL_H
#define RODEO_COMPILER_REPL_H

#include "lexer.h"
#include <stdio.h>

typedef enum { RDC_REPL_LINES, RDC_REPL_PROMPTS, RDC_REPL_JSON } RdcReplMode;
typedef enum {
    RDC_REPL_EVAL, RDC_REPL_TYPE, RDC_REPL_DEFS, RDC_REPL_RESET, RDC_REPL_LOAD, RDC_REPL_SAVE
} RdcReplAction;
typedef enum {
    RDC_REPL_OK, RDC_REPL_UNAVAILABLE, RDC_REPL_NO_MEMORY, RDC_REPL_IO_ERROR
} RdcReplStatus;

typedef struct RdcRepl RdcRepl;
struct RdcRepl {
    RdcReplMode mode;
    FILE *out, *err;
    void *context;
    /* Requests borrow UTF-8 bytes for this call only. Handle ordinary language
     * errors by rendering them and returning OK to continue. In JSON mode emit
     * one result line per request. RESET has no output in either mode because
     * the loop supplies its JSON acknowledgement after a successful reset. */
    RdcReplStatus (*request)(const RdcRepl *repl, RdcReplAction action, RdcText input);
    /* Optional editor hook. Offered every physical line before continuation
     * in PROMPTS mode only. The editor owns filtering, copying and recall. */
    void (*history)(void *context, RdcText line);
};

/* Caller owns all streams and session state. EOF and an invalid UTF-8 line
 * end the session quietly, discarding unfinished input. No terminal setup. */
RdcReplStatus rdc_repl_run(FILE *in, const RdcRepl *repl);

/* An editor owns its returned bytes until the next read. Interrupt discards
 * all pending lines. Restore terminal settings before returning to the loop. */
typedef enum { RDC_EDIT_LINE, RDC_EDIT_INTERRUPT, RDC_EDIT_EOF } RdcEditEvent;
typedef RdcReplStatus (*RdcReadLine)(void *editor, const char *prompt,
                                     RdcEditEvent *event, RdcText *line);
RdcReplStatus rdc_repl_edit(const RdcRepl *repl, RdcReadLine read_line, void *editor);

#endif
