#ifndef RODEO_INTERNAL_DRIVER_H
#define RODEO_INTERNAL_DRIVER_H

#include "../driver.h"
#include <limits.h>
#include <stddef.h>

/* The argv builder and the cache must agree on every effective flag. */
#define RDC_OPT "-O3"
#define RDC_STD "-std=c11"
#define RDC_THREADS "-pthread"
#define RDC_WITH_CURL "-DRD_WITH_CURL"
#define RDC_LINK_CURL "-lcurl"

typedef struct {
    char dir[PATH_MAX];
    char runtime[PATH_MAX + sizeof "/rodeo_rt.c"];
    char header[PATH_MAX + sizeof "/rodeo_rt.h"];
    char object[PATH_MAX + sizeof "/rodeo_rt.o"];
    char program[PATH_MAX + sizeof "/out.c"];
    char binary[PATH_MAX + sizeof "/a.out"];
} RdcWork;

/* Stage next to output for rename, or in TMPDIR for a descriptor result. */
int rdc_work_open(RdcWork *work, const char *output);
void rdc_work_close(RdcWork *work);
int rdc_write_file(const char *path, const void *data, size_t len);
RdcDriverResult rdc_build_runtime(char *cc, int http, char *runtime, char *include, char *object);
RdcDriverResult rdc_link(char *cc, int http, char *include, RdcWork *work);
RdcDriverResult rdc_invoke(const char *file, char *const argv[], RdcDriverStatus stage);

#endif
