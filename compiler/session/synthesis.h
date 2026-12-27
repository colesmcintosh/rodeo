#ifndef RODEO_SESSION_SYNTHESIS_H
#define RODEO_SESSION_SYNTHESIS_H

#include "session.h"

/* Read-only until free. Keep the session (including all AST owners), extra
 * input and any expression type alive. Literal updates are safe after build.
 * The borrowed declarations and statements are never relinked in place. */
typedef struct {
    RdcItem *items;
    RdcText *snapshot_names;
    size_t snapshot_count;
    RdcText result_name;
    struct RdcProgramStorage *storage;
} RdcSessionProgram;

/* Assemble retained declarations, an optional candidate declaration, and
 * main containing restored bindings followed by the extra statement list.
 * Checkers see the original extra statements, without result capture. */
RdcSessionStatus rdc_session_program(const RdcSession *s, const RdcItem *candidate,
                                     const RdcStmt *extra, RdcSessionProgram *out);

/* Assemble one checked input for evaluation. A known non-void expression
 * becomes a let named __repl_value. Snapshot names exclude this temporary. */
RdcSessionStatus rdc_session_eval_program(const RdcSession *s, const RdcStmt *stmt,
                                          const RdcTy *expr_ty, RdcSessionProgram *out);
void rdc_session_program_free(RdcSessionProgram *program);

/* For a successful eval program only. Paths are byte spans without a NUL.
 * Only capture needs a result path. Free the returned C string with free(). */
RdcSessionStatus rdc_session_epilogue(const RdcSessionProgram *program,
                                     RdcText snapshot_path, RdcText result_path,
                                     char **out);

#endif
