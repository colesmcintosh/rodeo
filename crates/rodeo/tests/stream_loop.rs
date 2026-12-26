use std::fs;
use std::process::Command;

fn ride(name: &str, src: &str) -> std::process::Output {
    let dir = std::env::temp_dir().join("rodeo-stream-loop");
    fs::create_dir_all(&dir).unwrap();
    let path = dir.join(name);
    fs::write(&path, src).unwrap();
    Command::new(env!("CARGO_BIN_EXE_rodeo"))
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap()
}

fn stdout_ok(output: &std::process::Output) -> String {
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    String::from_utf8_lossy(&output.stdout).into_owned()
}

#[test]
fn continue_skips_lines_from_lines() {
    let output = ride(
        "lines_continue.rodeo",
        r#"
fn main() -> !void {
    let body: str = "skip\nkeep\nskip\nkeep2\n"
    for line: str in body.lines() {
        if line == "skip" {
            continue
        }
        print(line)
    }
}
"#,
    );
    assert_eq!(stdout_ok(&output), "keep\nkeep2\n");
}

#[test]
fn continue_skips_empty_split_parts_without_hanging() {
    let output = ride(
        "split_continue.rodeo",
        r#"
fn main() -> !void {
    let line: str = "a,,b,"
    for part: str in line.split(",") {
        if part == "" {
            continue
        }
        print(part)
    }
}
"#,
    );
    assert_eq!(stdout_ok(&output), "a\nb\n");
}

#[test]
fn continue_in_nested_stream_loops_advances_the_inner_loop() {
    let output = ride(
        "nested_continue.rodeo",
        r#"
fn main() -> !void {
    let body: str = "a,skip,b\nskip,c\n"
    for line: str in body.lines() {
        if line.starts_with("skip") {
            continue
        }
        for part: str in line.split(",") {
            if part == "skip" {
                continue
            }
            print(part)
        }
    }
}
"#,
    );
    assert_eq!(stdout_ok(&output), "a\nb\n");
}

#[test]
fn break_still_leaves_a_lines_loop() {
    let output = ride(
        "lines_break.rodeo",
        r#"
fn main() -> !void {
    let body: str = "a\nb\nc\n"
    for line: str in body.lines() {
        if line == "b" {
            break
        }
        print(line)
    }
}
"#,
    );
    assert_eq!(stdout_ok(&output), "a\n");
}

#[test]
fn continue_still_works_in_list_range_and_while_loops() {
    let output = ride(
        "plain_continue.rodeo",
        r#"
fn main() -> !void {
    let xs: [str] = ["a", "skip", "b"]
    for x: str in xs {
        if x == "skip" {
            continue
        }
        print(x)
    }
    for i: i64 in 0..4 {
        if i == 1 {
            continue
        }
        print(str(i))
    }
    var n: i64 = 0
    while n < 4 {
        n = n + 1
        if n == 2 {
            continue
        }
        print("w{n}")
    }
}
"#,
    );
    assert_eq!(stdout_ok(&output), "a\nb\n0\n2\n3\nw1\nw3\nw4\n");
}

#[test]
fn stream_views_initialize_capacity_and_do_not_mutate_input() {
    let src = r#"
fn main() -> !void {
    let text: str = "a,b\nc,d\n"
    for line: str in text.lines() {
        for part: str in line.split(",") {
            var extended: str = part
            extended = extended + "!"
            print(extended)
            print(part)
        }
    }
    print(text)
}
"#;
    let (diagnostics, program) = rodeo::check::compile_check("stream-view.rodeo", src);
    assert!(diagnostics.is_empty(), "{diagnostics:?}");
    let generated = rodeo::codegen::emit_c(&program);
    // Both streamed line and split-part values are borrowed string views.
    assert_eq!(
        generated.matches(".as.s.cap = 0;").count(),
        2,
        "{generated}"
    );
    let output = ride("stream-view.rodeo", src);
    assert_eq!(
        stdout_ok(&output),
        "a!\na\nb!\nb\nc!\nc\nd!\nd\na,b\nc,d\n\n"
    );
}

#[test]
fn generated_static_literals_are_immutable_and_usable_in_c_calls() {
    let src = r#"
fn main() -> !void {
    var a: str = "abc"
    var b: str = "abc"
    a = a + "!"
    b = b + "?"
    print(a)
    print(b)
    print("abc")
    print("hi {a} bye")
    for part: str in "x,,y".split(",") {
        print("[{part}]")
    }
    let out: proc.Output = proc.run(["/bin/echo", "literal"])?
    print(out.stdout.trim())
}
"#;
    let (diagnostics, program) = rodeo::check::compile_check("static-literal.rodeo", src);
    assert!(diagnostics.is_empty(), "{diagnostics:?}");
    let generated = rodeo::codegen::emit_c(&program);
    assert!(
        generated.contains("rd_str_static(\"abc\", 3)"),
        "{generated}"
    );
    assert!(!generated.contains("rd_str_lit(\"abc\", 3)"), "{generated}");
    let output = ride("static-literal.rodeo", src);
    assert_eq!(
        stdout_ok(&output),
        "abc!\nabc?\nabc\nhi abc! bye\n[x]\n[]\n[y]\nliteral\n"
    );
}
