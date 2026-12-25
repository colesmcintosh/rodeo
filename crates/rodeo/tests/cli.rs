use std::process::Command;

fn rodeo() -> Command {
    Command::new(env!("CARGO_BIN_EXE_rodeo"))
}

#[test]
fn help_succeeds() {
    let output = rodeo().arg("help").output().unwrap();
    assert!(output.status.success());
    let stdout = String::from_utf8_lossy(&output.stdout);
    assert!(stdout.contains("ride"));
    assert!(stdout.contains("run"));
    assert!(stdout.contains("saddle"));
    assert!(stdout.contains("repl"));
}

#[test]
fn version_succeeds() {
    let output = rodeo().arg("version").output().unwrap();
    assert!(output.status.success());
    let stdout = String::from_utf8_lossy(&output.stdout);
    assert!(stdout.starts_with("rodeo "));
}

#[test]
fn aliases_are_accepted() {
    for cmd in [
        "ride", "run", "brand", "build", "wrangle", "fmt", "rope", "check", "saddle", "repl",
    ] {
        let output = rodeo().args([cmd, "--help"]).output().unwrap();
        assert!(
            output.status.success(),
            "{cmd} --help failed: {}",
            String::from_utf8_lossy(&output.stderr)
        );
    }
}

#[test]
fn corral_stub_succeeds() {
    let output = rodeo().arg("corral").output().unwrap();
    assert!(output.status.success());
    let stdout = String::from_utf8_lossy(&output.stdout);
    assert!(stdout.contains("stub"));
}

#[test]
fn pkg_alias_matches_corral() {
    let output = rodeo().arg("pkg").output().unwrap();
    assert!(output.status.success());
}

#[test]
fn unknown_command_exits_2() {
    let output = rodeo().arg("gallop").output().unwrap();
    assert_eq!(output.status.code(), Some(2));
    let stderr = String::from_utf8_lossy(&output.stderr);
    assert!(stderr.contains("unknown command"));
    assert!(stderr.contains("fix:"));
}

#[test]
fn rope_checks_a_valid_file() {
    let dir = std::env::temp_dir();
    let path = dir.join("rodeo_rope_ok.rodeo");
    std::fs::write(&path, "fn main() -> !void {\n    print(\"hello\")\n}\n").unwrap();
    let output = rodeo()
        .args(["rope", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "{}",
        String::from_utf8_lossy(&output.stderr)
    );
}

#[test]
fn rope_json_reports_fix() {
    let dir = std::env::temp_dir();
    let path = dir.join("rodeo_rope_bad.rodeo");
    std::fs::write(&path, "fn main() -> void {\n    let n: i64 = true\n}\n").unwrap();
    let output = rodeo()
        .args(["check", "--json", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert_eq!(output.status.code(), Some(1));
    let stdout = String::from_utf8_lossy(&output.stdout);
    assert!(stdout.contains("\"ok\": false"));
    assert!(stdout.contains("\"fix\""));
}

#[test]
fn wrangle_formats_file() {
    let dir = std::env::temp_dir();
    let path = dir.join("rodeo_fmt.rodeo");
    std::fs::write(&path, "fn main() -> !void {\nprint(\"hello\")\n}\n").unwrap();
    let output = rodeo()
        .args(["fmt", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "{}",
        String::from_utf8_lossy(&output.stderr)
    );
    let formatted = std::fs::read_to_string(&path).unwrap();
    assert!(formatted.contains("    print(\"hello\")"));
}

#[test]
fn ride_without_file_names_the_fix() {
    let output = rodeo().arg("ride").output().unwrap();
    assert_eq!(output.status.code(), Some(2));
    let stderr = String::from_utf8_lossy(&output.stderr);
    assert!(stderr.contains("fix:"));
    assert!(stderr.contains("script.rodeo"));
}
