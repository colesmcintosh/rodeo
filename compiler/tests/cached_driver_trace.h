/* Preincluded only for test-cached_driver. Keep arguments and paths out of
 * the trace. Evaluate each call once and return its original result. */
#ifndef RDC_CACHED_DRIVER_TRACE
#define RDC_CACHED_DRIVER_TRACE

#define _XOPEN_SOURCE 700
#define _POSIX_C_SOURCE 200809L
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

int rdc_trace_int(const char *caller, int line, const char *op, int result);
void *rdc_trace_ptr(const char *caller, int line, const char *op, void *result);

#define RDC_TRACE(fn, ...) rdc_trace_int(__func__, __LINE__, #fn, (fn)(__VA_ARGS__))
#define openat(...) RDC_TRACE(openat, __VA_ARGS__)
#define fcntl(...) RDC_TRACE(fcntl, __VA_ARGS__)
#define fstat(...) RDC_TRACE(fstat, __VA_ARGS__)
#define mkdirat(...) RDC_TRACE(mkdirat, __VA_ARGS__)
#define open(...) RDC_TRACE(open, __VA_ARGS__)
#define stat(...) RDC_TRACE(stat, __VA_ARGS__)
#define access(...) RDC_TRACE(access, __VA_ARGS__)
#define realpath(...) rdc_trace_ptr(__func__, __LINE__, "realpath", realpath(__VA_ARGS__))
#define mkdtemp(...) rdc_trace_ptr(__func__, __LINE__, "mkdtemp", mkdtemp(__VA_ARGS__))
#define fopen(...) rdc_trace_ptr(__func__, __LINE__, "fopen", fopen(__VA_ARGS__))

#endif
