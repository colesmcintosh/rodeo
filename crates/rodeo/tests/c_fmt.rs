//! Temporary oracle for the standalone C11 formatter.
use rodeo::fmt::format_source;
use std::fs;
use std::io::Write;
use std::path::Path;
use std::process::{Command, Stdio};

fn build(root: &Path, test: &str, binary: &Path) {
    let cc = std::env::var_os("CC").unwrap_or_else(|| "cc".into());
    let status = Command::new(cc)
        .current_dir(root.join("compiler"))
        .args(["-std=c11", "-Wall", "-Wextra", "-Wpedantic", "-Werror"])
        .args(["lexer.c", "expr.c", "block.c", "program.c", "fmt.c"])
        .args([test, "-o"])
        .arg(binary)
        .status()
        .unwrap();
    assert!(status.success());
}

fn run(probe: &Path, src: &str, status: i32) -> Vec<u8> {
    let mut child = Command::new(probe)
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .spawn()
        .unwrap();
    let bytes = src.as_bytes();
    child.stdin.take().unwrap().write_all(bytes).unwrap();
    let output = child.wait_with_output().unwrap();
    assert_eq!(output.status.code(), Some(status), "{src:?} {output:?}");
    output.stdout
}

fn compare(probe: &Path, src: &str) {
    match format_source("input", src) {
        Ok(expected) => {
            let bytes = run(probe, src, 0);
            assert_eq!(bytes, expected.as_bytes(), "{src:?}");
            let again = format_source("again", &expected).unwrap();
            assert_eq!(again, expected, "{src:?}");
            assert_eq!(run(probe, &expected, 0), bytes, "{src:?}");
        }
        Err(_) => assert!(run(probe, src, 1).is_empty(), "{src:?}"),
    }
}

#[test]
fn c_formatter_matches_reference() {
    let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("../..");
    let now = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .unwrap()
        .as_nanos();
    let work = std::env::temp_dir().join(format!("rodeo-c-fmt-{}-{now}", std::process::id()));
    fs::create_dir(&work).unwrap();
    let tests = work.join("tests");
    build(&root, "tests/fmt.c", &tests);
    assert!(Command::new(tests).status().unwrap().success());
    let probe = work.join("probe");
    build(&root, "tests/fmt_probe.c", &probe);

    for dir in ["examples", "cookbook", "benchmarks/rodeo"] {
        for entry in fs::read_dir(root.join(dir)).unwrap() {
            let mut path = entry.unwrap().path();
            if dir == "cookbook" && path.is_dir() {
                path = path.join("main.rodeo");
            }
            if path.is_file() && path.extension().is_some_and(|ext| ext == "rodeo") {
                compare(&probe, &fs::read_to_string(path).unwrap());
            }
        }
    }
    for src in [
        "",
        "// comment 🐴\r\n",
        "struct S{} enum E {} fn f()->void{}",
        "struct Row{x:i64 y:!mod.Box<[{str:U}],>}\nenum E{A, B(), C(x:T, y:T,)}",
        "fn f(a:T, b:!U,) -> ![T] {return mod.T{a:[1,2,], b:{\"a\":2}}}",
        "fn f()->void{ T{}\nf<>()\na < b > (c)\nf<T>(name: v, -x,)?[0].name }",
        "fn f()->void{ if a { if x {} else if y { return } else { g() } } }",
        "fn f()->void{for i:i64 in 1..n where i>2 {while more {break\ncontinue}}}",
        "fn f()->void{for row: T in rows{row.values[i]=x+y*2%3-4/2}}",
        "fn f()->i64{match x {A()=>return 0,B(k:i64, v:T)=>n=k,true=>f(),_=>{return 1}}}",
        "fn f()->void{print(\"🐴\0\\\"\\\\\\n\t\r {x} \\{ok\\}\")}",
        "fn f()->void{print(\"{f(\"ok\")} \\{x\\}\")}",
        "fn f()->void{[001ms,2s,3m,4h,9223372036854775807,1.00,1000000000000000.25]}",
        "fn f()->void{!(a==b||c!=d)&&x<=y&&v>=z}",
        "struct S { x T }",
        "fn f()->T{let x = 1\nreturn x}",
        "fn f()->T{return match x { _ => 0 }}",
        "fn f()->T{match x { _ => break }}",
        "fn f()->T{\"bad\\q\"}",
        "struct Good {} @",
    ] {
        compare(&probe, src);
    }

    // Probe binary64 boundaries, subnormals, and both neighbors of powers of two.
    let mut floats = String::from("fn f() -> void {\n");
    for exp in [1_u64, 2, 10, 900, 1023, 1073, 1200, 2046] {
        let bits = exp << 52;
        for x in [bits - 1, bits, bits + 1] {
            let s = f64::from_bits(x).to_string();
            floats.push_str(&s);
            if !s.contains('.') {
                floats.push_str(".0");
            }
            floats.push('\n');
        }
    }
    floats.push('}');
    compare(&probe, &floats);

    // The reference prints overflow as inf.0, which fails a second parse.
    let digits = "9".repeat(310);
    let src = format!("fn f() -> void {{ {digits}.0 }}");
    let overflow = format_source("input", &src).unwrap();
    assert!(format_source("again", &overflow).is_err());
    assert!(run(&probe, &overflow, 1).is_empty());
    let fixed = format!("fn f() -> void {{\n    {digits}.0\n}}\n");
    assert_eq!(run(&probe, &src, 0), fixed.as_bytes());
    assert_eq!(run(&probe, &fixed, 0), fixed.as_bytes());
    assert_eq!(format_source("again", &fixed).unwrap(), overflow);

    fs::remove_dir_all(work).unwrap();
}
