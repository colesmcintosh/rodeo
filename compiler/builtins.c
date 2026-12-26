#include "builtins.h"

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define TEXT(s) {s, sizeof(s) - 1}

static const RdcTy i64 = {.kind = RDC_TY_I64};
static const RdcTy f64 = {.kind = RDC_TY_F64};
static const RdcTy boolean = {.kind = RDC_TY_BOOL};
static const RdcTy str = {.kind = RDC_TY_STR};
static const RdcTy unit = {.kind = RDC_TY_VOID};
static const RdcTy error = {.kind = RDC_TY_ERROR};
static const RdcTy entry = {RDC_TY_STRUCT, .as.name = TEXT("fs.Entry")};
static const RdcTy output = {RDC_TY_STRUCT, .as.name = TEXT("proc.Output")};
static const RdcTy response = {RDC_TY_STRUCT, .as.name = TEXT("http.Response")};
static const RdcTy entries = {RDC_TY_LIST, .as.inner = &entry};
static const RdcTy strings = {RDC_TY_LIST, .as.inner = &str};

static const RdcTy result_i64 = {RDC_TY_RESULT, .as.inner = &i64};
static const RdcTy result_f64 = {RDC_TY_RESULT, .as.inner = &f64};
static const RdcTy result_str = {RDC_TY_RESULT, .as.inner = &str};
static const RdcTy result_void = {RDC_TY_RESULT, .as.inner = &unit};
static const RdcTy result_entries = {RDC_TY_RESULT, .as.inner = &entries};
static const RdcTy result_output = {RDC_TY_RESULT, .as.inner = &output};
static const RdcTy result_response = {RDC_TY_RESULT, .as.inner = &response};

static const RdcTy any_arg[] = {{.kind = RDC_TY_UNKNOWN}};
static const RdcTy i64_arg[] = {{.kind = RDC_TY_I64}};
static const RdcTy f64_arg[] = {{.kind = RDC_TY_F64}};
static const RdcTy str_arg[] = {{.kind = RDC_TY_STR}};
static const RdcTy strings_arg[] = {{RDC_TY_LIST, .as.inner = &str}};
static const RdcTy duration_arg[] = {{.kind = RDC_TY_DURATION}};
static const RdcTy two_str[] = {{.kind = RDC_TY_STR}, {.kind = RDC_TY_STR}};
static const RdcTy str_duration[] = {{.kind = RDC_TY_STR}, {.kind = RDC_TY_DURATION}};
static const RdcTy two_str_duration[] = {
    {.kind = RDC_TY_STR}, {.kind = RDC_TY_STR}, {.kind = RDC_TY_DURATION}
};

#define FN(name, args, ret) {TEXT(name), {RDC_TY_FN, .as.fn = {args, COUNT(args), &ret}}}
#define FN0(name, ret) {TEXT(name), {RDC_TY_FN, .as.fn = {NULL, 0, &ret}}}

const RdcBuiltinFn rdc_builtin_functions[] = {
    FN("print", str_arg, unit),
    FN("Error", str_arg, error),
    FN("str", any_arg, str),
    FN("i64.parse", str_arg, result_i64),
    FN("f64.parse", str_arg, result_f64),
    FN("i64.from_f64", f64_arg, i64),
    FN("f64.from_i64", i64_arg, f64),
    FN("fs.read", str_arg, result_str),
    FN("fs.write", two_str, result_void),
    FN("fs.append", two_str, result_void),
    FN("fs.exists", str_arg, boolean),
    FN("fs.remove", str_arg, result_void),
    FN("fs.mkdir", str_arg, result_void),
    FN("fs.walk", str_arg, result_entries),
    FN0("env.args", strings),
    FN("env.get", str_arg, result_str),
    FN("env.get_or", two_str, str),
    FN0("env.cwd", result_str),
    FN("proc.run", strings_arg, result_output),
    FN("time.sleep", duration_arg, unit),
    FN0("time.now_ms", i64),
    FN("time.duration_ms", duration_arg, i64),
    FN("http.get", str_arg, result_response),
    FN("http.get_timeout", str_duration, result_response),
    FN("http.post", two_str, result_response),
    FN("http.post_timeout", two_str_duration, result_response),
};
const size_t rdc_builtin_function_count = COUNT(rdc_builtin_functions);

static const RdcBuiltinField error_fields[] = {
    {TEXT("msg"), &str}, {TEXT("code"), &str}
};
static const RdcBuiltinField entry_fields[] = {
    {TEXT("path"), &str}, {TEXT("is_file"), &boolean},
    {TEXT("is_dir"), &boolean}, {TEXT("size"), &i64}
};
static const RdcBuiltinField output_fields[] = {
    {TEXT("stdout"), &str}, {TEXT("stderr"), &str}, {TEXT("status"), &i64}
};
static const RdcBuiltinField response_fields[] = {
    {TEXT("status"), &i64}, {TEXT("body"), &str}, {TEXT("ok"), &boolean}
};

#define STRUCT(name, fields) {TEXT(name), fields, COUNT(fields)}

const RdcBuiltinStruct rdc_builtin_structs[] = {
    STRUCT("Error", error_fields),
    STRUCT("fs.Entry", entry_fields),
    STRUCT("proc.Output", output_fields),
    STRUCT("http.Response", response_fields),
};
const size_t rdc_builtin_struct_count = COUNT(rdc_builtin_structs);
