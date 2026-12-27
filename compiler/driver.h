#ifndef RODEO_COMPILER_DRIVER_H
#define RODEO_COMPILER_DRIVER_H

typedef enum {
    RDC_DRIVER_OK,
    RDC_DRIVER_IO,          /* Invalid arguments, filesystem or wait error */
    RDC_DRIVER_INVOKE,      /* Could not start CC */
    RDC_DRIVER_CURL,        /* curl/curl.h probe failed */
    RDC_DRIVER_RUNTIME,     /* Compiling rodeo_rt.c failed */
    RDC_DRIVER_LINK,        /* Compiling and linking the program failed */
    RDC_DRIVER_RUN          /* Program exited nonzero or received a signal */
} RdcDriverStatus;

typedef struct {
    RdcDriverStatus status;
    /* errno for IO/INVOKE, exit code or negative signal for child failures. */
    int detail;
} RdcDriverResult;

/* Build a NUL-terminated, already-emitted C program on Unix. runtime_dir
 * must contain trusted rodeo_rt.c and rodeo_rt.h. Use a trusted output
 * directory: a successful build replaces output by rename. CC names one
 * executable (default "cc"). Compiler diagnostics inherit stderr.
 * No cache, runtime discovery, or execution of the resulting binary. */
RdcDriverResult rdc_compile_c(const char *source, const char *runtime_dir, const char *output);

#endif
