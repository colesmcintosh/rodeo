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
            TokenKind::Float(f) => write!(out, "Float {:016x}", f.to_bits()).unwrap(),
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
        .spawn()
        .unwrap();
    child.stdin.take().unwrap().write_all(source).unwrap();
    let output = child.wait_with_output().unwrap();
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
    for src in [
        "",
        "let var fn struct enum match for in where if else while break continue return true false",
        "let2 extern _ _9 falsey A0  // λ\r\n\t\r // EOF",
        "( ) { } [ ] , : . .. -> ? ! + - * / % = == != < <= > >= && ||\n",
        "0 0001 1..2 1. 1.foo 0.125 1.2e3 1.2.3 2msX 2mX 2s0 2h_ 1ms 1h 2m 3s",
        "9223372036854775807 9223372036854775808 9223372036854775808ms",
        "9223372036854775s 9223372036854776s 153722867280912m 153722867280913m",
        "2562047788015h 2562047788016h -1 9007199254740993.0",
        "\"\" \"🐎\\n\\t\\r\\\\\\\"\\{\\}\" \"{x.contains(\"a\")}\" \"{{}}\"",
        "\0 & | ; @\n\"a\0b\\q\\🐎\" \"unterminated\nlet\n\"ends\\",
        "\"escape\\\nnewline\" \"missing {brace\"",
    ] {
        compare(&probe, src.as_bytes());
    }
    compare(&probe, b"// invalid UTF-8 \xed\xa0\x80");
    let long = format!("{} 0.{}1", "9".repeat(4096), "0".repeat(500));
    compare(&probe, long.as_bytes());
    let mut mixed = String::new();
    for c in '\0'..='\u{7f}' {
        for next in ['=', '.', 'm', '/', '\n', '🐎'] {
            mixed.extend([c, next, '\n']);
        }
    }
    compare(&probe, mixed.as_bytes());
    fs::remove_dir_all(work).unwrap();
}
