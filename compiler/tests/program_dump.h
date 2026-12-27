#ifndef RODEO_TEST_PROGRAM_DUMP_H
#define RODEO_TEST_PROGRAM_DUMP_H

#include "../program.h"
#include "block_dump.h"

#include <stdlib.h>

static void named(const RdcToken *id, const char *tag) {
    line((RdcRange){id, id}, tag, id);
}

static void dump_fields(const RdcField *f) {
    for (; f; f = f->next) {
        named(f->name, "Field");
        types(f->type);
    }
}

static int dump_items(const RdcItem *item) {
    for (; item; item = item->next) {
        switch (item->kind) {
            case RDC_ITEM_STRUCT:
                line(item->range, "Struct", item->name);
                dump_fields(item->as.fields);
                break;
            case RDC_ITEM_ENUM:
                line(item->range, "Enum", item->name);
                for (const RdcVariant *v = item->as.variants; v; v = v->next) {
                    named(v->name, "Variant");
                    dump_fields(v->payload);
                }
                break;
            case RDC_ITEM_FN:
                line(item->range, "Fn", item->name);
                dump_fields(item->as.function.params);
                types(item->as.function.ret);
                if (dump_block(item->as.function.body)) return 2;
                break;
        }
    }
    return 0;
}

static int run_probe(int (*probe)(const char *, size_t)) {
    int status = 2;
    char *buf = NULL;
    size_t len = 0, cap = 0;
    while (!feof(stdin)) {
        if (len == cap) {
            if (cap > SIZE_MAX / 2) goto done;
            cap = cap ? cap * 2 : 4096;
            char *next = realloc(buf, cap);
            if (!next) goto done;
            buf = next;
        }
        len += fread(buf + len, 1, cap - len, stdin);
        if (ferror(stdin)) goto done;
    }
    status = probe(buf, len);
done:
    free(buf);
    return fflush(stdout) || ferror(stdout) ? 2 : status;
}

#endif
