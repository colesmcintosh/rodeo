/* From the repository root:
 * cc -Icompiler -std=c11 -Wall -Wextra -Wpedantic -Werror compiler/types.c compiler/builtins.c compiler/tests/builtins.c -o test-builtins
 * ./test-builtins > actual && cmp compiler/tests/builtins.expected actual
 * Expected bytes come from e7d86308cdbdfdaebd032302244830ae95ac5271
 * builtin_functions (name and Ty::Fn Display), then builtin_structs
 * (struct name and indented field names with Ty Display).
 */
#include "../builtins.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static void print_name(RdcText name) {
    assert(name.data && name.len);
    fwrite(name.data, 1, name.len, stdout);
}

static void print_type(const RdcTy *ty) {
    char buf[128];
    size_t n = rdc_ty_display(ty, buf, sizeof buf);
    assert(n < sizeof buf);
    putchar(' ');
    fwrite(buf, 1, n, stdout);
    putchar('\n');
}

int main(void) {
    assert(rdc_builtin_function_count == 26);
    assert(rdc_builtin_struct_count == 4);
    for (size_t i = 0; i < rdc_builtin_function_count; ++i) {
        const RdcBuiltinFn *fn = &rdc_builtin_functions[i];
        assert(fn->signature.kind == RDC_TY_FN);
        print_name(fn->name);
        print_type(&fn->signature);
    }

    /* Display alone cannot distinguish Error from a named type or a
     * struct from an enum with the same name. */
    assert(rdc_builtin_functions[1].signature.as.fn.ret->kind == RDC_TY_ERROR);
    const RdcTy *walk = rdc_ty_result_inner(rdc_builtin_functions[13].signature.as.fn.ret);
    assert(walk && walk->kind == RDC_TY_LIST);
    assert(walk->as.inner->kind == RDC_TY_STRUCT);
    const RdcTy *run = rdc_ty_result_inner(rdc_builtin_functions[18].signature.as.fn.ret);
    assert(run && run->kind == RDC_TY_STRUCT);
    for (size_t i = 22; i < 26; ++i) {
        const RdcTy *http = rdc_ty_result_inner(rdc_builtin_functions[i].signature.as.fn.ret);
        assert(http && http->kind == RDC_TY_STRUCT);
    }

    for (size_t i = 0; i < rdc_builtin_struct_count; ++i) {
        const RdcBuiltinStruct *s = &rdc_builtin_structs[i];
        fputs("struct ", stdout);
        print_name(s->name);
        putchar('\n');
        for (size_t j = 0; j < s->field_count; ++j) {
            fputs("  ", stdout);
            print_name(s->fields[j].name);
            print_type(s->fields[j].ty);
        }
    }
    return (fflush(stdout) == EOF || ferror(stdout)) ? EXIT_FAILURE : EXIT_SUCCESS;
}
