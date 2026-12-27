use super::{block::block, build, record, ty};
use rodeo::ast::{Field, Item};
use std::fmt::Write as _;
use std::fs;
use std::io::Write;
use std::path::Path;
use std::process::{Command, Stdio};

struct Scratch<'a>(&'a Path);

impl Drop for Scratch<'_> {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(self.0);
    }
}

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

fn compare(probe: &Path, src: &str, want: i32, transcript: &mut String) {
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
    assert_eq!(status, want, "{src:?}");
    check_stdin(probe, src, &expected, status);
    // Hash the Rust records, independently of the C probe's output.
    write!(transcript, "{src}\0{status}\0{expected}\0").unwrap();
}

pub(super) fn check_stdin(probe: &Path, src: &str, expected: &str, status: i32) {
    let mut child = Command::new(probe)
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped())
        .spawn()
        .unwrap();
    let bytes = src.as_bytes();
    child.stdin.take().unwrap().write_all(bytes).unwrap();
    let output = child.wait_with_output().unwrap();
    assert_eq!(output.status.code(), Some(status), "{src:?} {output:?}");
    assert!(output.stderr.is_empty(), "{src:?} {output:?}");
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
    let _cleanup = Scratch(&work);
    let tests = work.join("tests");
    let sources = ["block.c", "program.c", "tests/program.c"];
    build(&root, &sources, &tests);
    assert!(Command::new(tests).status().unwrap().success());
    let probe = work.join("probe");
    let sources = ["block.c", "program.c", "tests/program_dump.c"];
    build(&root, &sources, &probe);

    let mut transcript = String::new();
    for file in super::FILES.lines() {
        let src = fs::read_to_string(root.join(file)).unwrap();
        compare(&probe, &src, 0, &mut transcript);
    }
    for line in include_str!("program_cases.txt").lines() {
        let (status, source) = line.split_once(':').unwrap();
        let src = source.replace(r"\r", "\r").replace(r"\n", "\n");
        compare(&probe, &src, status.parse().unwrap(), &mut transcript);
    }

    let transcript = std::thread::Builder::new()
        .stack_size(32 * 1024 * 1024)
        .spawn(move || {
            let limit = "!".repeat(255);
            let valid = format!("fn f() -> {limit}T {{}}");
            compare(&probe, &valid, 0, &mut transcript);
            let second = format!("fn g() -> {limit}T {{}} struct S {{}}");
            let src = format!("fn f() -> !{limit}T {{}} {second}");
            compare(&probe, &src, 1, &mut transcript);
            transcript
        })
        .unwrap()
        .join()
        .unwrap();

    fs::write(work.join("program.out"), transcript).unwrap();
    let manifest = root.join("crates/rodeo/tests/c_expr/program.sha256");
    let verify = |tool: &str, args: &[&str]| {
        Command::new(tool)
            .args(args)
            .arg("-c")
            .arg(&manifest)
            .current_dir(&work)
            .status()
    };
    let result = verify("sha256sum", &[]).or_else(|_| verify("shasum", &["-a", "256"]));
    assert!(result.unwrap().success());
}
