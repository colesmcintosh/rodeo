use super::{build, program::check_stdin};
use rodeo::diag::render_json;
use rodeo::repl::Session;
use std::fs;
use std::path::Path;
use std::process::Command;

#[test]
fn c_repl_input_matches_session_syntax() {
    let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("../..");
    let now = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .unwrap()
        .as_nanos();
    let pid = std::process::id();
    let work = std::env::temp_dir().join(format!("rodeo-repl-input-{pid}-{now}"));
    fs::create_dir(&work).unwrap();
    let mut sources = [
        "block.c",
        "program.c",
        "repl_parse.c",
        "repl_input.c",
        "diagnostic.c",
        "tests/repl_input.c",
    ];
    let tests = work.join("tests");
    build(&root, &sources, &tests);
    assert!(Command::new(tests).status().unwrap().success());
    let probe = work.join("probe");
    sources[5] = "tests/repl_input_probe.c";
    build(&root, &sources, &probe);

    // These inputs either stop before checking or pass in an empty session.
    let session = Session::new();
    for src in [
        "",
        "\t\r\n\u{85}\u{a0}\u{2003}\u{3000}",
        "// 🐴\n",
        "\u{2003}x",
        "\0",
        "let = @;",
        "struct S { x T }",
        "fn main() -> void { let x = 2\n}",
        "fn main() -> void {} 2",
        "fn main() -> void { @ }",
        " \nfn main() -> !void {\n}\n",
        "return",
        "  return \"🐴\"",
        "return 1 +\n 2",
        "break",
        "break 2",
        "continue",
        "fn helper() -> i64 { return 1 }",
        "struct Row { x: i64 }",
        "enum Color { Red Blue }",
        "while false { break\ncontinue }",
        "let n: i64 = 7",
        "var n: i64 = 8",
        "1 + 2",
        "true",
        "\"hi\"",
    ] {
        let result = session.check_input(src);
        let json = render_json("<saddle>", &result.diagnostics);
        let expected = format!("{:?}\n{json}", result.kind);
        let status = i32::from(!result.diagnostics.is_empty());
        check_stdin(&probe, src, &expected, status);
    }
    fs::remove_dir_all(work).unwrap();
}
