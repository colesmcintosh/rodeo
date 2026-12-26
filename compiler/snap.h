#ifndef RODEO_COMPILER_SNAP_H
#define RODEO_COMPILER_SNAP_H

#include "lexer.h" /* RdcText */
#include <stdbool.h>

typedef struct RdcSnapVal RdcSnapVal;
typedef struct RdcSnapField RdcSnapField;
typedef struct RdcSnapEntry RdcSnapEntry;

typedef struct {
    bool is_str;
    union { RdcText str; int64_t integer; } as;
} RdcSnapKey;

typedef enum {
    RDC_SNAP_VOID, RDC_SNAP_I64, RDC_SNAP_F64, RDC_SNAP_BOOL, RDC_SNAP_STR,
    RDC_SNAP_DUR, RDC_SNAP_LIST, RDC_SNAP_MAP, RDC_SNAP_STRUCT, RDC_SNAP_ENUM,
    RDC_SNAP_OK, RDC_SNAP_ERR, RDC_SNAP_OTHER
} RdcSnapKind;

struct RdcSnapVal {
    RdcSnapKind kind;
    union {
        int64_t integer; /* also duration in milliseconds */
        double floating;
        bool boolean;
        RdcText str;
        struct { const RdcSnapVal *items; size_t count; } list;
        struct { const RdcSnapEntry *entries; size_t count; } map;
        struct { RdcText name; const RdcSnapField *fields; size_t count; } record;
        const RdcSnapVal *inner; /* Ok or Err. Err contains a struct. */
    } as;
};

struct RdcSnapField { RdcText name; RdcSnapVal value; };
struct RdcSnapEntry { RdcSnapKey key; RdcSnapVal value; };

typedef struct {
    const RdcSnapField *bindings;
    size_t count;
    void *storage;
} RdcSnapshot;

#define RDC_SNAP_MAX_DEPTH 256

/* Return NULL on success or a static error message on failure. Pass fresh
 * output storage. Success owns all decoded data, including length-delimited
 * UTF-8 strings (no terminator required). Failure leaves the result empty. */
const char *rdc_read_snapshot(const unsigned char *bytes, size_t len, RdcSnapshot *out);
void rdc_snapshot_free(RdcSnapshot *snapshot);

#endif
