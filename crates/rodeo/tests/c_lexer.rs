//! Temporary migration oracle. The standalone C probe has no Rust dependency.
use rodeo::lexer::{lex, TokenKind};
use rodeo::span::Span;
use std::fmt::Write as _;
use std::fs;
use std::io::Write as _;
use std::path::Path;
use std::process::{Command, Stdio};

fn span(out: &mut String, s: Span) {
    write!(
        out,
        "{} {} {} {} {} {} ",
        s.start, s.end, s.start_line, s.start_col, s.end_line, s.end_col
    )
    .unwrap();
}

fn hex(out: &mut String, s: &str) {
    for byte in s.bytes() {
        write!(out, "{byte:02x}").unwrap();
    }
}

// Match the test probe's lossless records, including recovered tokens, EOF,
// empty strings, NULs, f64 bit patterns and zero-width diagnostics.
fn reference(bytes: &[u8]) -> (i32, String) {
    let Ok(src) = std::str::from_utf8(bytes) else {
        return (1, "E0403\n".into());
    };
    let result = lex("test.rodeo", src);
    let mut out = String::new();
    for t in result.tokens {
        span(&mut out, t.span);
        match t.kind {
            TokenKind::Ident(s) => {
                out.push_str("Ident ");
                hex(&mut out, &s);
            }
            TokenKind::Str(s) => {
                out.push_str("Str ");
                hex(&mut out, &s);
            }
            TokenKind::Int(n) => write!(out, "Int {n}").unwrap(),
            TokenKind::Float(f, _) => write!(out, "Float {:016x}", f.to_bits()).unwrap(),
            TokenKind::Duration { amount, unit } => {
                write!(out, "Duration {amount}{}", unit.as_str()).unwrap();
            }
            kind => write!(out, "{kind:?}").unwrap(),
        }
        out.push('\n');
    }
    for d in &result.diagnostics {
        span(&mut out, d.span);
        write!(out, "{} ", d.code).unwrap();
        hex(&mut out, &d.message);
        out.push(' ');
        hex(&mut out, &d.fix);
        out.push('\n');
    }
    (i32::from(!result.diagnostics.is_empty()), out)
}

fn compare(probe: &Path, source: &[u8]) {
    let mut child = Command::new(probe)
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped())
        .spawn()
        .unwrap();
    child.stdin.take().unwrap().write_all(source).unwrap();
    let output = child.wait_with_output().unwrap();
    assert!(output.stderr.is_empty(), "{output:?}");
    let (status, text) = reference(source);
    assert_eq!(output.status.code(), Some(status), "{source:?}");
    assert_eq!(
        String::from_utf8(output.stdout).unwrap(),
        text,
        "{source:?}"
    );
}

fn build(root: &Path, test: &str, binary: &Path) {
    let cc = std::env::var_os("CC").unwrap_or_else(|| "cc".into());
    let status = Command::new(cc)
        .current_dir(root.join("compiler"))
        .args(["-std=c11", "-Wall", "-Wextra", "-Wpedantic", "-Werror"])
        .args(["lexer.c", test, "-o"])
        .arg(binary)
        .status()
        .unwrap();
    assert!(status.success());
}

#[test]
fn c_lexer_matches_reference() {
    let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("../..");
    let now = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .unwrap()
        .as_nanos();
    let work = std::env::temp_dir().join(format!("rodeo-lexer-{}-{now}", std::process::id()));
    fs::create_dir(&work).unwrap();
    let tests = work.join("tests");
    build(&root, "tests/lexer.c", &tests);
    assert!(Command::new(tests).status().unwrap().success());
    let probe = work.join("probe");
    build(&root, "tests/dump.c", &probe);

    for dir in ["examples", "cookbook", "benchmarks/rodeo"] {
        for entry in fs::read_dir(root.join(dir)).unwrap() {
            let mut path = entry.unwrap().path();
            if dir == "cookbook" && path.is_dir() {
                path = path.join("main.rodeo");
            }
            if path.is_file() && path.extension().is_some_and(|ext| ext == "rodeo") {
                compare(&probe, &fs::read(path).unwrap());
            }
        }
    }
    let generator = work.join("lexer-cases");
    build(&root, "tests/lexer_cases.c", &generator);
    let cases = work.join("cases");
    fs::create_dir(&cases).unwrap();
    assert!(Command::new(generator)
        .current_dir(&cases)
        .status()
        .unwrap()
        .success());
    let mut inputs: Vec<_> = fs::read_dir(cases)
        .unwrap()
        .map(|e| e.unwrap().path())
        .collect();
    inputs.sort();
    assert_eq!(inputs.len(), 14);
    for path in inputs {
        compare(&probe, &fs::read(path).unwrap());
    }
    fs::remove_dir_all(work).unwrap();
}
