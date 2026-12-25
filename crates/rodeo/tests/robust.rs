use std::fs;
use std::process::Command;

fn rodeo() -> Command {
    Command::new(env!("CARGO_BIN_EXE_rodeo"))
}

#[test]
fn deep_parens_are_a_diagnostic() {
    let mut src = String::from("fn main() -> !void {\n    print(str(");
    src.push_str(&"(".repeat(3000));
    src.push('1');
    src.push_str(&")".repeat(3000));
    src.push_str("))\n}\n");
    let dir = std::env::temp_dir().join("rodeo-robust");
    fs::create_dir_all(&dir).unwrap();
    let path = dir.join("deep.rodeo");
    fs::write(&path, src).unwrap();
    let output = rodeo()
        .args(["rope", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(!output.status.success());
    let err = String::from_utf8_lossy(&output.stderr);
    assert!(err.contains("nesting is too deep"), "{err}");
}

#[test]
fn json_on_invalid_utf8() {
    let dir = std::env::temp_dir().join("rodeo-robust");
    fs::create_dir_all(&dir).unwrap();
    let path = dir.join("bad.rodeo");
    fs::write(&path, [0xff, 0xfe, 0xfd]).unwrap();
    let output = rodeo()
        .args(["rope", "--json", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(!output.status.success());
    let stdout = String::from_utf8_lossy(&output.stdout);
    assert!(stdout.trim_start().starts_with('{'), "{stdout}");
    assert!(stdout.contains("UTF-8"), "{stdout}");
}

#[test]
fn json_on_missing_file() {
    let output = rodeo()
        .args(["rope", "--json", "/tmp/rodeo-missing-file.rodeo"])
        .output()
        .unwrap();
    assert!(!output.status.success());
    let stdout = String::from_utf8_lossy(&output.stdout);
    assert!(stdout.trim_start().starts_with('{'), "{stdout}");
}

#[test]
fn deep_recursion_reports_stack_overflow() {
    let dir = std::env::temp_dir().join("rodeo-robust");
    std::fs::create_dir_all(&dir).unwrap();
    let path = dir.join("rec.rodeo");
    std::fs::write(
        &path,
        "fn rec(n: i64) -> i64 {\n    if n == 0 { return 0 }\n    return rec(n - 1) + 1\n}\nfn main() -> !void {\n    print(str(rec(2000000)))\n}\n",
    )
    .unwrap();
    let output = Command::new(env!("CARGO_BIN_EXE_rodeo"))
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(!output.status.success());
    let err = String::from_utf8_lossy(&output.stderr);
    assert!(err.contains("stack overflow (recursion too deep)"), "{err}");
}

#[test]
fn runtime_crash_prints_error() {
    let dir = std::env::temp_dir().join("rodeo-robust");
    fs::create_dir_all(&dir).unwrap();
    let path = dir.join("div0.rodeo");
    fs::write(
        &path,
        "fn main() -> !void {\n    let n: i64 = 1 / 0\n    print(str(n))\n}\n",
    )
    .unwrap();
    let output = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(!output.status.success());
    let err = String::from_utf8_lossy(&output.stderr);
    assert!(err.contains("error:"), "{err}");
}
