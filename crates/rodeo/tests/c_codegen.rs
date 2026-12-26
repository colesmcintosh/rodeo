//! Exercise the C11 boxed slice against codegen.rs at e7d86308.
use rodeo::{check, codegen, lexer, parser};
use std::fmt::Write;
use std::fs;
use std::path::Path;
use std::process::Command;

// Boxed test functions. The match arms expose the payloads and tags that
// the runtime returns from parsing, independently of Result propagation.
const FUNCTIONS: &str = r#"
fn pair(a: str, b: str) -> str { return a + b }
fn hello() -> str { return "hello" }
fn tap(s: str) -> str {
    print(s)
    return s
}
fn show_i64(v: !i64) -> void {
    match v {
        Ok(n: i64) => print(str(n)),
        Err(e: Error) => print(e.msg),
    }
}
fn show_f64(v: !f64) -> void {
    match v {
        Ok(n: f64) => print(str(n)),
        Err(e: Error) => print(e.msg),
    }
}
"#;

fn reference(expressions: &[&str], calls: bool) -> String {
    let mut src = String::from(if calls { FUNCTIONS } else { "" });
    src.push_str("fn main() -> !void {\nlet x: i64 = 7\nlet y: i64 = 2\nlet z: i64 = 0\n");
    for expr in expressions {
        if calls {
            writeln!(src, "{expr}").unwrap();
        } else {
            writeln!(src, "print(str({expr}))").unwrap();
        }
    }
    src.push_str("}\n");
    let lexed = lexer::lex("test", &src);
    assert!(lexed.diagnostics.is_empty(), "{src}");
    let parsed = parser::parse("test", lexed.tokens);
    assert!(parsed.diagnostics.is_empty(), "{src}");
    let checked = check::check("test", &parsed.program);
    assert!(checked.diagnostics.is_empty(), "{:?}", checked.diagnostics);
    // As in the REPL, keep x, y and z boxed. Native literal-only arithmetic
    // is still selected by emit_expr and is compared at runtime below.
    codegen::emit_c_with_epilogue(&parsed.program, Some("\n"))
}

fn cc() -> Command {
    let mut cc = Command::new(std::env::var_os("CC").unwrap_or_else(|| "cc".into()));
    cc.args(["-std=c11", "-O3"]);
    cc
}

#[test]
fn boxed_expressions() {
    let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("../..");
    let now = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .unwrap()
        .as_nanos();
    let dir = std::env::temp_dir().join(format!("rodeo-codegen-{}-{now}", std::process::id()));
    fs::create_dir(&dir).unwrap();
    let probe = dir.join("probe");
    let unit = dir.join("unit");
    for (sources, exe) in [
        (&["tests/codegen.c"][..], &unit),
        (&["codegen.c", "tests/codegen_dump.c"][..], &probe),
    ] {
        let status = cc()
            .current_dir(root.join("compiler"))
            .args([
                "-Wall",
                "-Wextra",
                "-Wpedantic",
                "-Werror",
                "lexer.c",
                "expr.c",
            ])
            .args(sources)
            .arg("-o")
            .arg(exe)
            .status()
            .unwrap();
        assert!(status.success());
    }
    assert!(Command::new(unit).status().unwrap().success());
    let runtime = root.join("crates/rodeo/runtime");
    let object = dir.join("rodeo_rt.o");
    assert!(cc()
        .args(["-pthread", "-c"])
        .arg(runtime.join("rodeo_rt.c"))
        .arg("-o")
        .arg(&object)
        .status()
        .unwrap()
        .success());

    let compare = |expressions: &[&str], exact: bool, stdout: &str, stderr: &str| {
        let result = Command::new(&probe).args(expressions).output().unwrap();
        assert!(result.status.success(), "{expressions:?}");
        let emitted = String::from_utf8(result.stdout).unwrap();
        let (candidate, oracle) = if let Some(body) = expressions.strip_prefix(&["--calls"]) {
            // The C slice emits only the calls. Supply declarations, helper
            // definitions and an otherwise empty main from the same fixture.
            let mut harness = reference(&[], true);
            let at = harness.find("\n    return rd_ok(rd_void());").unwrap();
            harness.insert_str(at, &emitted);
            (harness, reference(body, true))
        } else {
            (emitted, reference(expressions, false))
        };
        if exact {
            assert_eq!(candidate, oracle);
        }
        for code in [candidate, oracle] {
            let src = dir.join("test.c");
            let exe = dir.join("test");
            fs::write(&src, code).unwrap();
            let status = cc()
                .args(["-pthread", "-I"])
                .arg(&runtime)
                .arg(&src)
                .arg(&object)
                .arg("-o")
                .arg(&exe)
                .status()
                .unwrap();
            assert!(status.success());
            let run = Command::new(&exe).output().unwrap();
            assert_eq!(run.status.code(), Some(i32::from(!stderr.is_empty())));
            assert_eq!(run.stdout, stdout.as_bytes());
            assert_eq!(run.stderr, stderr.as_bytes());
        }
    };

    compare(
        &[
            "x",
            "-x",
            "x + y * -x",
            "(x - y) / y",
            "x % y",
            "x == y",
            "x != y",
            "x < y",
            "x <= x",
            "x > y",
            "y >= x",
            "!false",
            "9223372036854775807",
            "3ms",
            "4s",
            "5m",
            "6h",
            "1m == 60s",
            "0.0",
            "-3.25",
            "0.1",
            "0.0001",
            "0.00001",
            "1000000000000000.25",
            "10000000000000000.0",
            r#""""#,
            r#""é🐎\{ok\}\n\r\t\\\"""#,
            r#""left" + "right""#,
            "false && x / z == y",
            "true || (x % z != y && false)",
            "!(x > y && (false || y > z))",
            "(true && false) == (false || true)",
        ],
        true,
        concat!(
            "7\n-7\n-7\n2\n1\nfalse\ntrue\nfalse\ntrue\ntrue\nfalse\ntrue\n9223372036854775807\n",
            "3ms\n4000ms\n300000ms\n21600000ms\ntrue\n0\n-3.25\n0.1\n0.0001\n",
            "1e-05\n1e+15\n1e+16\n\né🐎{ok}\n\r\t\\\"\nleftright\nfalse\ntrue\nfalse\nfalse\n",
        ),
        "",
    );
    compare(
        &["1 + 2 * 3", "9 % 2", "1.5 / 0.5", "3.25 <= 4.5"],
        false,
        "7\n1\n3\ntrue\n",
        "",
    );
    compare(
        &["true && x / z > y"],
        true,
        "",
        "error: division by zero\n",
    );
    compare(
        &["false || x % z < y"],
        true,
        "",
        "error: division by zero\n",
    );
    compare(
        &["9223372036854775807 + x"],
        true,
        "",
        "error: integer overflow\n",
    );
    compare(
        &[
            "--calls",
            "print(pair(hello(), pair(\" \", str(x))))",
            "print(str(i64.from_f64(-3.75)))",
            "print(f64.from_i64(x).fmt(y))",
            "print(str(time.duration_ms(2s)))",
            "print(str(env.args().len()))",
            r#"print(" a,b,c ".trim().split(",").slice(1, 3).join("-").upper())"#,
            r#"print(str("🐎".len()))"#,
            r#"print(str("abc".contains("b") && "abc".starts_with("a")))"#,
            r#"print(str(false && x / z == y).replace(str(true || false), str(false || true)))"#,
            r#"print(pair(str(false || x > y), str(true && x < y)))"#,
            r#"print(str(tap("once").len() > z || tap("skipped").len() > y))"#,
            r#"show_i64(i64.parse("42"))"#,
            r#"show_i64("bad".to_i64())"#,
            r#"show_f64(f64.parse("bad"))"#,
            r#"show_f64("3.25".to_f64())"#,
        ],
        true,
        concat!(
            "hello 7\n-3\n7.00\n2000\n0\nB-C\n4\ntrue\nfalse\ntruefalse\n",
            "once\ntrue\n42\ninvalid i64\ninvalid f64\n3.25\n",
        ),
        "",
    );
    compare(
        &["--calls", "print(hello())", "print(x.fmt(21))"],
        true,
        "hello\n",
        "error: fmt decimals must be between 0 and 20\n",
    );
    compare(
        &["--calls", r#"print(hello().slice(0, x))"#],
        true,
        "",
        "error: string slice out of bounds\n",
    );
    fs::remove_dir_all(dir).unwrap();
}
