use std::fs;
use std::process::Command;

fn ride(name: &str, src: &str) -> std::process::Output {
    let dir = std::env::temp_dir().join("rodeo-short-circuit");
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
fn and_skips_out_of_bounds_index() {
    let output = ride(
        "index.rodeo",
        r#"
fn main() -> !void {
    let xs: [i64] = [4, 1, 3]
    let j: i64 = 0
    let x: i64 = 2
    if j > 0 && xs[j - 1] > x {
        print("shift")
    } else {
        print("stop")
    }
}
"#,
    );
    assert_eq!(stdout_ok(&output), "stop\n");
}

#[test]
fn side_effects_follow_short_circuit() {
    let output = ride(
        "side.rodeo",
        r#"
fn mark(label: str, value: bool) -> bool {
    print(label)
    return value
}

fn main() -> !void {
    if mark("L", false) && mark("R", true) {
        print("and-true")
    } else {
        print("and-false")
    }
    if mark("A", true) || mark("B", false) {
        print("or-true")
    } else {
        print("or-false")
    }
    if mark("C", true) && mark("D", false) {
        print("both")
    } else {
        print("and-right")
    }
}
"#,
    );
    assert_eq!(
        stdout_ok(&output),
        "L\nand-false\nA\nor-true\nC\nD\nand-right\n"
    );
}

#[test]
fn nested_short_circuit_and_conditions() {
    let output = ride(
        "nested.rodeo",
        r#"
fn mark(label: str, value: bool) -> bool {
    print(label)
    return value
}

fn boom() -> !bool {
    print("boom")
    return Err(error: Error("no"))
}

fn main() -> !void {
    if (mark("a", false) && mark("b", true)) || mark("c", true) {
        print("nested")
    }
    var n: i64 = 0
    while n < 1 && mark("w", true) {
        n = n + 1
    }
    if false && boom()? {
        print("unreachable")
    } else {
        print("skipped-try")
    }
}
"#,
    );
    assert_eq!(stdout_ok(&output), "a\nc\nnested\nw\nskipped-try\n");
}
