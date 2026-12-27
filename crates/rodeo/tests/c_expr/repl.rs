use super::program::{check_stdin, item_record};
use super::{block::statement, build, record};
use rodeo::parser::{parse_repl, repl_needs_more, ReplInput};
use std::fs;
use std::path::Path;
use std::process::Command;

fn compare(probe: &Path, src: &str) {
    let lexed = rodeo::lexer::lex("entry", src);
    let count = lexed.diagnostics.len();
    let more = u8::from(repl_needs_more(src));
    let mut expected = format!("{more} {count} ");
    // Compare even pending and malformed inputs. The interactive caller
    // decides when to submit an entry or stop on a lexical error.
    let parsed = parse_repl("entry", lexed.tokens);
    match &parsed.input {
        ReplInput::Empty => expected.push_str("Empty\n"),
        ReplInput::Item(item) => {
            expected.push_str("Item\n");
            item_record(&mut expected, item);
        }
        ReplInput::Stmt(stmt) => {
            expected.push_str("Stmt\n");
            statement(&mut expected, stmt);
        }
    }
    let status = i32::from(count != 0 || !parsed.diagnostics.is_empty());
    for d in parsed.diagnostics {
        let tag = format!("{}\t{}\t{}", d.code, d.message, d.fix);
        record(&mut expected, d.span, &tag);
    }
    check_stdin(probe, src, &expected, status);
}

#[test]
fn c_repl_matches_reference() {
    let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("../..");
    let now = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .unwrap()
        .as_nanos();
    let pid = std::process::id();
    let work = std::env::temp_dir().join(format!("rodeo-repl-parse-{pid}-{now}"));
    fs::create_dir(&work).unwrap();
    let tests = work.join("tests");
    let test = "tests/repl_parse.c";
    let mut sources = ["block.c", "program.c", "repl_parse.c", test];
    build(&root, &sources, &tests);
    assert!(Command::new(tests).status().unwrap().success());
    let probe = work.join("probe");
    sources[3] = "tests/repl_dump.c";
    build(&root, &sources, &probe);

    for src in [
        "",
        " \n\r\n",
        "\n// comment 🐴\r\n",
        "struct S { x: i64 }",
        "\n\nenum E {A, B(v: [T])}\n",
        "fn add(a: i64, b: i64) -> i64 {\nreturn a + b\n}\n",
        "fn bad() -> void {let x = 1\nreturn}",
        "fn f() -> void {",
        "enum E { A(x) }",
        "struct S {} enum T {}",
        "fn f() -> T {} \n// extra\n fn g() -> T {}",
        "let n: i64 = 42",
        "var n: i64 = 1",
        "let n = 1",
        "let n: i64 =\n4",
        "let n: i64 = match ok {true => 1, false => 0}",
        "a.b[2] = x?",
        "1 +\n2 * 3",
        "foo<mod.T>(\nname: \"🐴\",\n)?",
        "return\nf()",
        "break",
        "continue",
        "if true {\n print(1)\n} else { print(2) }",
        "while ready { break }",
        "for i: i64 in 0..n where i > 2 { print(i) }",
        "match x { A => return 0, _ => { return 1 } }",
        "match x { true => break, false => continue }\nf()",
        "1\n2",
        "x y",
        "}",
        ")(",
        "([)]",
        "({]})",
        "x + // (",
        "x // +",
        "//",
        "// {\r(",
        "// ignored [\n(",
        "x // )\n[1]",
        "\"(//[\"",
        "\"escaped \\\"{[\"",
        "\"escaped backslash \\\\\" +",
        "\"unclosed (",
        "\"unfinished +",
        "\"unfinished\\",
        "\"\\🐴[\"",
        "\"//\"\n// {",
        "x +\0",
        "x\0(",
        "x +🐴",
        "@ let x: i64 = 2",
        "1 ?",
    ] {
        compare(&probe, src);
    }
    let operators = "+ - * / % = < > ! & | , . : && || == != <= >= ->";
    for op in operators.split_whitespace() {
        compare(&probe, &format!("x {op} \t\r\n"));
    }
    for c in (9..=13)
        .chain(0x2000..=0x200b)
        .chain([32, 0x1c, 0x85, 0xa0, 0x1680])
        .chain([0x2028, 0x2029, 0x202f, 0x205f, 0x3000, 0xfeff])
    {
        let space = char::from_u32(c).unwrap();
        compare(&probe, &format!("x +{space}"));
    }
    std::thread::Builder::new()
        .stack_size(32 * 1024 * 1024)
        .spawn(move || {
            for n in [254, 255] {
                let bangs = "!".repeat(n);
                compare(&probe, &format!("{bangs}x"));
            }
        })
        .unwrap()
        .join()
        .unwrap();
    fs::remove_dir_all(work).unwrap();
}
