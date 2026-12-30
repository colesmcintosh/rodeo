//! Exercise the C11 boxed slice against codegen.rs at e7d86308.
use rodeo::{check, codegen, lexer, parser};
use std::fmt::Write;
use std::fs;
use std::path::Path;
use std::process::Command;

fn reference(expressions: &[&str]) -> String {
    let mut src =
        String::from("fn main() -> !void {\nlet x: i64 = 7\nlet y: i64 = 2\nlet z: i64 = 0\n");
    for expr in expressions {
        writeln!(src, "print(str({expr}))").unwrap();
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
        let candidate = String::from_utf8(result.stdout).unwrap();
        let oracle = reference(expressions);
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
            "false && x / z == y",
            "true || (x % z != y && false)",
            "!(x > y && (false || y > z))",
            "(true && false) == (false || true)",
        ],
        true,
        concat!(
            "7\n-7\n-7\n2\n1\nfalse\ntrue\nfalse\ntrue\ntrue\nfalse\ntrue\n9223372036854775807\n",
            "3ms\n4000ms\n300000ms\n21600000ms\ntrue\n0\n-3.25\n0.1\n0.0001\n",
            "1e-05\n1e+15\n1e+16\nfalse\ntrue\nfalse\nfalse\n",
        ),
        "",
    );
    // The C11 boxed slice still emits the previous unescaped UTF-8 form.
    // Runtime output must stay identical after the production emitter change.
    compare(
        &[r#""""#, r#""é🐎\{ok\}\n\r\t\\\"""#, r#""left" + "right""#],
        false,
        "\né🐎{ok}\n\r\t\\\"\nleftright\n",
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
    fs::remove_dir_all(dir).unwrap();
}
