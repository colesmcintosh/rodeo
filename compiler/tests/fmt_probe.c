/* Read a complete UTF-8 source on stdin. Never write partial syntax on error. */
#include "../fmt.h"

#include <stdio.h>
#include <stdlib.h>

int main(void) {
    char *src = NULL;
    size_t len = 0, cap = 0;
    int result = 2;
    while (!feof(stdin)) {
        if (len == cap) {
            if (cap > SIZE_MAX / 2) goto done;
            cap = cap ? cap * 2 : 4096;
            char *next = realloc(src, cap);
            if (!next) goto done;
            src = next;
        }
        len += fread(src + len, 1, cap - len, stdin);
        if (ferror(stdin)) goto done;
    }
    RdcFormatted formatted;
    RdcFmtStatus status = rdc_format_source(src, len, &formatted);
    if (status == RDC_FMT_OK) {
        if (fwrite(formatted.data, 1, formatted.len, stdout) == formatted.len && !fflush(stdout))
            result = 0;
    } else if (status == RDC_FMT_INVALID_SOURCE && !formatted.data && !formatted.len) {
        result = 1;
    }
    rdc_formatted_free(&formatted);
done:
    free(src);
    return result;
}
