//! Compare checker output only on programs accepted by both parsers.
use super::build;
use rodeo::{check, diag, lexer, parser};
use std::fmt::Write;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;

struct Scratch(PathBuf);

impl Drop for Scratch {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

fn compare(probe: &Path, file: &str, source: &str, valid: bool) {
    let lexed = lexer::lex(file, source);
    assert!(lexed.diagnostics.is_empty(), "{file} failed to lex");
    let parsed = parser::parse(file, lexed.tokens);
    assert!(parsed.diagnostics.is_empty(), "{file} failed to parse");
    let diagnostics = check::check(file, &parsed.program).diagnostics;
    assert_eq!(diagnostics.is_empty(), valid, "{file}: {diagnostics:?}");

    let mut expected = diag::render_json(file, &diagnostics);
    // Check scalar offsets, order and duplicates before CLI deduplication.
    for d in &diagnostics {
        writeln!(expected, "{} {}", d.span.start, d.span.end).unwrap();
        expected.push_str(&diag::render_json(file, std::slice::from_ref(d)));
    }

    let output = Command::new(probe).args([file, source]).output().unwrap();
    let status = i32::from(!valid);
    assert_eq!(output.status.code(), Some(status), "{file}: {output:?}");
    assert!(output.stderr.is_empty(), "{file}: {output:?}");
    let actual = String::from_utf8(output.stdout).unwrap();
    assert_eq!(actual, expected, "{file}");
}

#[test]
fn c_checker_matches_reference() {
    let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("../..");
    let now = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .unwrap()
        .as_nanos();
    let dir = std::env::temp_dir().join(format!("rodeo-check-{}-{now}", std::process::id()));
    fs::create_dir(&dir).unwrap();
    let scratch = Scratch(dir);
    let probe = scratch.0.join("check");
    build(
        &root,
        &[
            "block.c",
            "program.c",
            "diagnostic.c",
            "types.c",
            "builtins.c",
            "scopes.c",
            "methods.c",
            "check.c",
            "tests/check_dump.c",
        ],
        &probe,
    );

    for file in super::FILES.lines() {
        let source = fs::read_to_string(root.join(file)).unwrap();
        compare(&probe, file, &source, true);
    }
    // Avoid tied suggestions and bare variants shared by multiple enums.
    // Rust's randomized map order can select different winners in those cases.
    for case in include_str!("check_cases.txt").split("\n---\n") {
        let (header, source) = case.split_once('\n').unwrap();
        let (outcome, file) = header.split_once(' ').unwrap();
        let valid = match outcome {
            "ok" => true,
            "error" => false,
            _ => panic!("invalid fixture header {header}"),
        };
        compare(&probe, file, source, valid);
    }
}
