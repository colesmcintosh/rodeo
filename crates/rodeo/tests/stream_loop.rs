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
