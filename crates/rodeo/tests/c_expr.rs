//! Test-only oracle for the standalone C parsers and checker.
use rodeo::ast::{Expr, ExprKind, Type, TypeKind};
use rodeo::span::Span;
use std::fmt::Write;
use std::fs;
use std::path::Path;
use std::process::Command;

#[path = "c_expr/block.rs"]
mod block;
#[path = "c_expr/check.rs"]
mod check;
#[path = "c_expr/program.rs"]
mod program;
#[path = "c_expr/repl.rs"]
mod repl;
#[path = "c_expr/repl_input.rs"]
mod repl_input;

const FILES: [&str; 13] = [
    "benchmarks/rodeo/hello.rodeo",
    "benchmarks/rodeo/http.rodeo",
    "benchmarks/rodeo/workloads.rodeo",
    "cookbook/01-github-repos/main.rodeo",
    "cookbook/02-csv-report/main.rodeo",
    "cookbook/03-log-scan/main.rodeo",
    "cookbook/04-uptime-check/main.rodeo",
    "cookbook/05-dupe-finder/main.rodeo",
    "cookbook/06-git-stats/main.rodeo",
    "examples/git_head.rodeo",
    "examples/hello.rodeo",
    "examples/json_repo.rodeo",
    "examples/wordcount.rodeo",
];

fn record(out: &mut String, s: Span, tag: &str) {
    writeln!(
        out,
        "{} {} {} {} {} {} {tag}",
        s.start, s.end, s.start_line, s.start_col, s.end_line, s.end_col
    )
    .unwrap();
}

fn ty(out: &mut String, t: &Type) {
    match &t.kind {
        TypeKind::Named { name, args } => {
            record(out, t.span, &format!("Named {name}"));
            for arg in args {
                ty(out, arg);
            }
        }
        TypeKind::Result(inner) => {
            record(out, t.span, "Result");
            ty(out, inner);
        }
        TypeKind::List(inner) => {
            record(out, t.span, "ListType");
            ty(out, inner);
        }
        TypeKind::Map { key, value } => {
            record(out, t.span, "MapType");
            ty(out, key);
            ty(out, value);
        }
    }
}

fn tree(out: &mut String, e: &Expr) {
    use ExprKind::*;
    let span = e.span;
    match &e.kind {
        Int(_) => record(out, span, "Int"),
        Float(_) => record(out, span, "Float"),
        Bool(_) => record(out, span, "Bool"),
        Str(_) => record(out, span, "Str"),
        Duration { .. } => record(out, span, "Duration"),
        Ident(_) => record(out, span, "Ident"),
        Unary { op, expr } => {
            record(out, span, &format!("{op:?}"));
            tree(out, expr);
        }
        Binary { op, left, right } => {
            record(out, span, &format!("{op:?}"));
            tree(out, left);
            tree(out, right);
        }
        Call {
            callee,
            type_args,
            args,
        } => {
            record(out, span, "Call");
            tree(out, callee);
            for t in type_args {
                ty(out, t);
            }
            for a in args {
                if let Some(name) = &a.name {
                    record(out, a.span, &format!("Arg {name}"));
                } else {
                    record(out, a.span, "Arg");
                }
                tree(out, &a.value);
            }
        }
        Field { base, name } => {
            record(out, span, &format!("Field {name}"));
            tree(out, base);
        }
        Index { base, index } => {
            record(out, span, "Index");
            tree(out, base);
            tree(out, index);
        }
        Try { expr } => {
            record(out, span, "Try");
            tree(out, expr);
        }
        Group(expr) => {
            record(out, span, "Group");
            tree(out, expr);
        }
        List(items) => {
            record(out, span, "List");
            for item in items {
                tree(out, item);
            }
        }
        Map(entries) => {
            record(out, span, "Map");
            for (key, value) in entries {
                tree(out, key);
                tree(out, value);
            }
        }
        StructLit { name, fields } => {
            record(out, span, &format!("Struct {name}"));
            for (field, value) in fields {
                writeln!(out, "FieldName {field}").unwrap();
                tree(out, value);
            }
        }
    }
}

fn compare(probe: &Path, src: &str) {
    let lexed = rodeo::lexer::lex("expr", src);
    assert!(lexed.diagnostics.is_empty(), "{src:?}");
    let parsed = rodeo::parser::parse_expression("expr", lexed.tokens);
    let mut expected = String::new();
    if let Some(expr) = parsed.expr {
        tree(&mut expected, &expr);
    }
    let status = i32::from(!parsed.diagnostics.is_empty());
    for d in parsed.diagnostics {
        let tag = format!("{}\t{}\t{}", d.code, d.message, d.fix);
        record(&mut expected, d.span, &tag);
    }
    check_probe(probe, src, &expected, status);
}

fn check_probe(probe: &Path, src: &str, expected: &str, status: i32) {
    let output = Command::new(probe).arg(src).output().unwrap();
    assert_eq!(output.status.code(), Some(status), "{src:?} {output:?}");
    let actual = String::from_utf8(output.stdout).unwrap();
    assert_eq!(actual, expected, "{src:?}");
}

fn build(root: &Path, sources: &[&str], binary: &Path) {
    let cc = std::env::var_os("CC").unwrap_or_else(|| "cc".into());
    let status = Command::new(cc)
        .current_dir(root.join("compiler"))
        .args(["-std=c11", "-Wall", "-Wextra", "-Wpedantic", "-Werror"])
        .args(["lexer.c", "expr.c"])
        .args(sources)
        .arg("-o")
        .arg(binary)
        .status()
        .unwrap();
    assert!(status.success());
}

#[test]
fn c_expression_matches_reference() {
    let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("../..");
    let now = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .unwrap()
        .as_nanos();
    let work = std::env::temp_dir().join(format!("rodeo-expr-{}-{now}", std::process::id()));
    fs::create_dir(&work).unwrap();
    let tests = work.join("tests");
    build(&root, &["tests/expr.c"], &tests);
    assert!(Command::new(tests).status().unwrap().success());
    let probe = work.join("probe");
    build(&root, &["tests/expr_dump.c"], &probe);

    let ops = "+ - * / % < <= > >= == != && ||";
    for a in ops.split_whitespace() {
        for b in ops.split_whitespace() {
            compare(&probe, &format!("x {a} y {b} z"));
        }
    }
    for src in [
        "",
        "1.25 + -3 * 5s",
        "(!flag || !!false) && true",
        "-x.y[1 + n]?.method(key: 2, -z,)?",
        "f()()(true)??.x",
        "a +\n -b",
        "\n-1",
        "x\ny",
        "x y",
        "f(\n \"🐴\", // comment\r\n next: 5ms,\n)",
        "a < b > (c)",
        "a < b > c",
        "a < b == c > (d)",
        "a <\n b > (c)",
        "a < b >\n(c)",
        "a < b < c > (d)",
        "f<>()",
        "json.parse<task.Handle<![{str: mod.Item}]>, T,>(x)?",
        "mod.Row { xs: [1, 2,], data: {\"x\": 3}, }",
        "Point {}.x",
        "[[], {}, f({x: y})]",
        "f<[T>(x)",
        "f<{T}>(x)",
        "f<{K:V>(x)",
        "f<,>(x)",
        "f<T.>(x)",
        "f<A<T V>>(x)",
        "a.",
        "xs[1",
        "f(x",
        "a.b.c { x: 1 }",
        "T { x: 1, 2 }",
        "T { x }",
        "T { x: 1",
        "(x",
        "[1",
        "{a}",
        "{a: b",
        "a +",
        "f<T U>(x)",
        "a +\n (x\n)",
    ] {
        compare(&probe, src);
    }

    // The debug Rust parser needs more than the test thread's default stack
    // to reach its own limit on nested parentheses.
    std::thread::Builder::new()
        .stack_size(32 * 1024 * 1024)
        .spawn(move || {
            for n in [127, 128] {
                let src = format!("{}x{}", "(".repeat(n), ")".repeat(n));
                compare(&probe, &src);
            }
            for n in [253, 254, 255] {
                let prefix = "!".repeat(n);
                compare(&probe, &format!("{prefix}x"));
                compare(&probe, &format!("f<{prefix}T>()"));
            }
        })
        .unwrap()
        .join()
        .unwrap();
    fs::remove_dir_all(work).unwrap();
}
