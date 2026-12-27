#ifndef RODEO_COMPILER_SESSION_H
#define RODEO_COMPILER_SESSION_H

#include "../program.h"
#include "../types.h"

typedef enum {
    RDC_SESSION_OK, RDC_SESSION_DUPLICATE, RDC_SESSION_INVALID, RDC_SESSION_NO_MEMORY
} RdcSessionStatus;

/* One checked input. Both AST pointers NULL means empty. For a declaration
 * or binding, owner must keep the original AST, tokens, lexer storage,
 * original source and entire semantic type graph alive until release(owner).
 * Other statements only need their source after commit. */
typedef struct {
    RdcText source;
    const RdcItem *item;
    const RdcStmt *stmt;
    const RdcTy *ty;       /* resolved type for let/var */
    RdcText placeholder;   /* initial restore literal for let/var */
    void *owner;
    void (*release)(void *owner);
} RdcSessionInput;

typedef struct RdcSessionItem {
    RdcText source;
    const RdcItem *ast;
    struct RdcSessionItem *next;
} RdcSessionItem;

typedef struct RdcSessionBody {
    RdcText source;
    struct RdcSessionBody *next;
} RdcSessionBody;

typedef struct RdcSessionBinding {
    RdcText name, literal;
    const RdcType *type_ast;
    const RdcTy *ty;
    bool mutable;
    struct RdcSessionBinding *next;
} RdcSessionBinding;

/* Initialize with {0}. Read-only views in insertion order. Nodes and ASTs
 * stay valid until reset. Literal bytes can also change on update. */
typedef struct {
    RdcSessionItem *items, *last_item;
    RdcSessionBody *body, *last_body;
    RdcSessionBinding *bindings, *last_binding;
    size_t binding_count;
    struct RdcSessionNode *top;
} RdcSession;

/* Commit only after checking and any required execution succeeded. Success
 * consumes and clears input. On error neither argument changes. Discard a
 * rejected input instead of committing it. Reset also frees all storage. */
RdcSessionStatus rdc_session_commit(RdcSession *s, RdcSessionInput *input);
void rdc_session_discard(RdcSessionInput *input);
void rdc_session_reset(RdcSession *s);

typedef struct { RdcText name, literal; } RdcLiteralUpdate;

/* Snapshot names borrow their bytes. Pass {0} for no extra binding.
 * Free the returned array. Updates copy already reconstructed literals
 * as one batch. Unknown names and the expression result are ignored. */
RdcSessionStatus rdc_session_snapshot_names(const RdcSession *s, RdcText extra,
                                            RdcText **names, size_t *count);
RdcSessionStatus rdc_session_update(RdcSession *s, const RdcLiteralUpdate *updates,
                                    size_t count);

/* Free returned buffers. NULL signals failure. Length excludes the final
 * NUL and includes embedded NULs. Definitions use the JSON value convention
 * (newline-separated, no trailing newline). */
char *rdc_session_defs(const RdcSession *s, size_t *len);
char *rdc_session_save(const RdcSession *s, size_t *len);

#endif
