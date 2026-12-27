use super::{block::block, build, record, ty};
use rodeo::ast::{Field, Item};
use std::fs;
use std::io::Write;
use std::path::Path;
use std::process::{Command, Stdio};

fn fields(out: &mut String, fields: &[Field]) {
    for f in fields {
        record(out, f.span, &format!("Field {}", f.name));
        ty(out, &f.ty);
    }
}

pub(super) fn item_record(out: &mut String, item: &Item) {
    match item {
        Item::Struct(s) => {
            record(out, s.span, &format!("Struct {}", s.name));
            fields(out, &s.fields);
        }
        Item::Enum(e) => {
            record(out, e.span, &format!("Enum {}", e.name));
            for v in &e.variants {
                record(out, v.span, &format!("Variant {}", v.name));
                fields(out, &v.payload);
            }
        }
        Item::Fn(f) => {
            record(out, f.span, &format!("Fn {}", f.name));
            fields(out, &f.params);
            ty(out, &f.ret);
            block(out, &f.body);
        }
    }
}

fn compare(probe: &Path, src: &str) {
    let lexed = rodeo::lexer::lex("program", src);
    assert!(lexed.diagnostics.is_empty(), "{src:?}");
    let parsed = rodeo::parser::parse("program", lexed.tokens);
    let mut expected = String::new();
    for item in &parsed.program.items {
        item_record(&mut expected, item);
    }
    let status = i32::from(!parsed.diagnostics.is_empty());
    for d in parsed.diagnostics {
        let tag = format!("{}\t{}\t{}", d.code, d.message, d.fix);
        record(&mut expected, d.span, &tag);
    }
    check_stdin(probe, src, &expected, status);
}

pub(super) fn check_stdin(probe: &Path, src: &str, expected: &str, status: i32) {
    let mut child = Command::new(probe)
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .spawn()
        .unwrap();
    let bytes = src.as_bytes();
    child.stdin.take().unwrap().write_all(bytes).unwrap();
    let output = child.wait_with_output().unwrap();
    assert_eq!(output.status.code(), Some(status), "{src:?} {output:?}");
    let actual = String::from_utf8(output.stdout).unwrap();
    assert_eq!(actual, expected, "{src:?}");
}

#[test]
fn c_programs_match_reference() {
    let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("../..");
    let now = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .unwrap()
        .as_nanos();
    let work = std::env::temp_dir().join(format!("rodeo-program-{}-{now}", std::process::id()));
    fs::create_dir(&work).unwrap();
    let tests = work.join("tests");
    let sources = ["block.c", "program.c", "tests/program.c"];
    build(&root, &sources, &tests);
    assert!(Command::new(tests).status().unwrap().success());
    let probe = work.join("probe");
    let sources = ["block.c", "program.c", "tests/program_dump.c"];
    build(&root, &sources, &probe);

    for file in super::FILES.lines() {
        compare(&probe, &fs::read_to_string(root.join(file)).unwrap());
    }
    for src in [
        "",
        "\n// 🐴\r\n",
        "// 🐴\r\nstruct S { x: T y: ![mod.Row<A, B>], z:\n{str: i64} }",
        "struct Empty {}enum E {}fn f() -> void {}",
        "enum E { None() One(x: !T) Pair(\na: T,\nb: [{str: U}],\n), }",
        "fn f(\nx: ![T], y: mod.U<V>,\n) ->\n!T { return x[0] }",
        "enum E { A B(x: T) }\nfn f(e: E) -> T { match e { B(x: T) => return x, A => f(e) } }",
        "let x: i64 = 1\nreturn x\nstruct S {}",
        "struct enum fn",
        "struct S ( x: T ) enum X {}",
        "struct S { , }",
        "struct S { x T } fn kept() -> T {}",
        "struct S { x: T",
        "enum E ( X )",
        "enum E { 1 }",
        "enum E { X(0: T) }",
        "enum E { X(v T) }",
        "enum E { X(v: T w: U) }",
        "enum E { X(v: T)",
        "fn f -> void {}",
        "fn f(1: i64) -> void {}",
        "fn f(x T) -> void {}",
        "fn f(x: T y: U) -> void {}",
        "fn f() T {} fn kept() -> void {}",
        "fn f() -> Bad. {} struct Next {}",
        "fn f() -> void\n{ return }\nfn g() -> void {}",
        "fn f() -> T {let x = 1\nreturn x} bad enum E { A }",
        "fn f() -> void { if flag { return }",
        "fn f() -> void { let n: T = match x { _ => 1 } }\nstruct S { z: } enum E {}",
        "struct S { a: [T } enum E { A(v: {str T}) } fn f() -> void {return}",
    ] {
        compare(&probe, src);
    }

    std::thread::Builder::new()
        .stack_size(32 * 1024 * 1024)
        .spawn(move || {
            let limit = "!".repeat(255);
            compare(&probe, &format!("fn f() -> {limit}T {{}}"));
            let second = format!("fn g() -> {limit}T {{}} struct S {{}}");
            let src = format!("fn f() -> !{limit}T {{}} {second}");
            compare(&probe, &src);
        })
        .unwrap()
        .join()
        .unwrap();
    fs::remove_dir_all(work).unwrap();
}
