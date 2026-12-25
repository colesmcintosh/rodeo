use crate::types::Ty;

#[derive(Debug, Clone)]
pub struct FnSig {
    pub name: &'static str,
    pub params: Vec<Ty>,
    pub ret: Ty,
}

pub fn builtin_functions() -> Vec<FnSig> {
    vec![
        sig("print", vec![Ty::Str], Ty::Void),
        sig("Error", vec![Ty::Str], Ty::Error),
        sig("str", vec![Ty::Unknown], Ty::Str),
        sig("i64.parse", vec![Ty::Str], Ty::Result(Box::new(Ty::I64))),
        sig("f64.parse", vec![Ty::Str], Ty::Result(Box::new(Ty::F64))),
        sig("i64.from_f64", vec![Ty::F64], Ty::I64),
        sig("f64.from_i64", vec![Ty::I64], Ty::F64),
        sig("fs.read", vec![Ty::Str], Ty::Result(Box::new(Ty::Str))),
        sig(
            "fs.write",
            vec![Ty::Str, Ty::Str],
            Ty::Result(Box::new(Ty::Void)),
        ),
        sig(
            "fs.append",
            vec![Ty::Str, Ty::Str],
            Ty::Result(Box::new(Ty::Void)),
        ),
        sig("fs.exists", vec![Ty::Str], Ty::Bool),
        sig("fs.remove", vec![Ty::Str], Ty::Result(Box::new(Ty::Void))),
        sig("fs.mkdir", vec![Ty::Str], Ty::Result(Box::new(Ty::Void))),
        sig(
            "fs.walk",
            vec![Ty::Str],
            Ty::Result(Box::new(Ty::List(Box::new(Ty::Struct("fs.Entry".into()))))),
        ),
        sig("env.args", vec![], Ty::List(Box::new(Ty::Str))),
        sig("env.get", vec![Ty::Str], Ty::Result(Box::new(Ty::Str))),
        sig("env.get_or", vec![Ty::Str, Ty::Str], Ty::Str),
        sig("env.cwd", vec![], Ty::Result(Box::new(Ty::Str))),
        sig(
            "proc.run",
            vec![Ty::List(Box::new(Ty::Str))],
            Ty::Result(Box::new(Ty::Struct("proc.Output".into()))),
        ),
        sig("time.sleep", vec![Ty::Duration], Ty::Void),
        sig("time.now_ms", vec![], Ty::I64),
        sig("time.duration_ms", vec![Ty::Duration], Ty::I64),
        sig(
            "http.get",
            vec![Ty::Str],
            Ty::Result(Box::new(Ty::Struct("http.Response".into()))),
        ),
        sig(
            "http.get_timeout",
            vec![Ty::Str, Ty::Duration],
            Ty::Result(Box::new(Ty::Struct("http.Response".into()))),
        ),
        sig(
            "http.post",
            vec![Ty::Str, Ty::Str],
            Ty::Result(Box::new(Ty::Struct("http.Response".into()))),
        ),
        sig(
            "http.post_timeout",
            vec![Ty::Str, Ty::Str, Ty::Duration],
            Ty::Result(Box::new(Ty::Struct("http.Response".into()))),
        ),
    ]
}

fn sig(name: &'static str, params: Vec<Ty>, ret: Ty) -> FnSig {
    FnSig { name, params, ret }
}

pub fn builtin_structs() -> Vec<(&'static str, Vec<(&'static str, Ty)>)> {
    vec![
        ("Error", vec![("msg", Ty::Str), ("code", Ty::Str)]),
        (
            "fs.Entry",
            vec![
                ("path", Ty::Str),
                ("is_file", Ty::Bool),
                ("is_dir", Ty::Bool),
                ("size", Ty::I64),
            ],
        ),
        (
            "proc.Output",
            vec![
                ("stdout", Ty::Str),
                ("stderr", Ty::Str),
                ("status", Ty::I64),
            ],
        ),
        (
            "http.Response",
            vec![("status", Ty::I64), ("body", Ty::Str), ("ok", Ty::Bool)],
        ),
    ]
}

pub fn method_sig(recv: &Ty, name: &str) -> Option<(Vec<Ty>, Ty)> {
    match recv {
        Ty::List(elem) => match name {
            "len" => Some((vec![], Ty::I64)),
            "push" => Some((vec![(**elem).clone()], Ty::Void)),
            "get" => Some((vec![Ty::I64], Ty::Result(elem.clone()))),
            "slice" => Some((vec![Ty::I64, Ty::I64], recv.clone())),
            "contains" if elem.is_comparable() => Some((vec![(**elem).clone()], Ty::Bool)),
            "sort" if elem.is_comparable() => Some((vec![], Ty::Void)),
            "join" if **elem == Ty::Str => Some((vec![Ty::Str], Ty::Str)),
            _ => None,
        },
        Ty::Map(k, v) => match name {
            "len" => Some((vec![], Ty::I64)),
            "get_or" => Some((vec![(**k).clone(), (**v).clone()], (**v).clone())),
            "has" => Some((vec![(**k).clone()], Ty::Bool)),
            "keys" => Some((vec![], Ty::List(k.clone()))),
            "set" => Some((vec![(**k).clone(), (**v).clone()], Ty::Void)),
            _ => None,
        },
        Ty::Str => match name {
            "len" => Some((vec![], Ty::I64)),
            "lines" => Some((vec![], Ty::List(Box::new(Ty::Str)))),
            "split" => Some((vec![Ty::Str], Ty::List(Box::new(Ty::Str)))),
            "trim" | "lower" | "upper" => Some((vec![], Ty::Str)),
            "contains" | "starts_with" | "ends_with" => Some((vec![Ty::Str], Ty::Bool)),
            "replace" => Some((vec![Ty::Str, Ty::Str], Ty::Str)),
            "slice" => Some((vec![Ty::I64, Ty::I64], Ty::Str)),
            "to_i64" => Some((vec![], Ty::Result(Box::new(Ty::I64)))),
            "to_f64" => Some((vec![], Ty::Result(Box::new(Ty::F64)))),
            _ => None,
        },
        Ty::F64 | Ty::I64 => match name {
            "fmt" => Some((vec![Ty::I64], Ty::Str)),
            _ => None,
        },
        _ => None,
    }
}

pub fn suggest_stdlib(name: &str) -> Option<&'static str> {
    match name {
        "fs.read_text" | "fs.read_lines" | "fs.read_file" => Some("use `fs.read(path)`"),
        "fs.write_text" | "fs.write_file" => Some("use `fs.write(path, contents)`"),
        "proc.shell" | "proc.exec" => {
            Some("use `proc.run([\"cmd\", \"arg\"])` with an argument list")
        }
        "http.get_with_timeout" => Some("use `http.get_timeout(url, 5s)`"),
        "time.sleep_secs" | "time.sleep_ms" => Some("use `time.sleep(1s)` with a duration literal"),
        "len" => Some("use `xs.len()` as a method"),
        "map.get" => Some("use `m.get_or(k, default)`"),
        _ => None,
    }
}
