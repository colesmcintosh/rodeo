use std::io::Write;
use std::process::{Command, Stdio};

fn rodeo() -> Command {
    Command::new(env!("CARGO_BIN_EXE_rodeo"))
}

fn saddle(script: &str) -> (i32, String, String) {
    run_repl(&["saddle"], script)
}

fn run_repl(args: &[&str], script: &str) -> (i32, String, String) {
    let mut child = rodeo()
        .args(args)
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped())
        .spawn()
        .unwrap();
    child
        .stdin
        .as_mut()
        .unwrap()
        .write_all(script.as_bytes())
        .unwrap();
    let output = child.wait_with_output().unwrap();
    (
        output.status.code().unwrap_or(1),
        String::from_utf8_lossy(&output.stdout).into_owned(),
        String::from_utf8_lossy(&output.stderr).into_owned(),
    )
}

#[test]
fn definitions_then_use() {
    let (code, stdout, stderr) = saddle(
        "fn add(a: i64, b: i64) -> i64 {\n    return a + b\n}\nlet n: i64 = add(20, 22)\nn\n:quit\n",
    );
    assert_eq!(code, 0, "stderr: {stderr}\nstdout: {stdout}");
    assert!(stdout.contains("=> 42 : i64"), "stdout: {stdout}");
}

#[test]
fn errors_then_recovery() {
    let (code, stdout, stderr) = saddle("let n: i64 = true\nlet n: i64 = 7\nn\n:quit\n");
    assert_eq!(code, 0, "stderr: {stderr}\nstdout: {stdout}");
    let combined = format!("{stdout}{stderr}");
    assert!(combined.contains("fix:"), "combined: {combined}");
    assert!(stdout.contains("=> 7 : i64"), "stdout: {stdout}");
}

#[test]
fn earlier_print_does_not_run_again() {
    let (code, stdout, stderr) = saddle("print(\"once\")\nlet n: i64 = 1\nn + 1\n:quit\n");
    assert_eq!(code, 0, "stderr: {stderr}\nstdout: {stdout}");
    assert_eq!(stdout.matches("once").count(), 1, "stdout: {stdout}");
    assert!(stdout.contains("=> 2 : i64"), "stdout: {stdout}");
}

#[test]
fn multiline_input_when_braces_are_open() {
    let (code, stdout, stderr) =
        saddle("fn add(a: i64, b: i64) -> i64 {\n    return a + b\n}\nadd(2, 3)\n:quit\n");
    assert_eq!(code, 0, "stderr: {stderr}\nstdout: {stdout}");
    assert!(stdout.contains("=> 5 : i64"), "stdout: {stdout}");
}

#[test]
fn save_output_compiles_and_runs() {
    let dir = std::env::temp_dir().join("rodeo-repl-save");
    std::fs::create_dir_all(&dir).unwrap();
    let path = dir.join("session.rodeo");
    let script = format!(
        "fn add(a: i64, b: i64) -> i64 {{\n    return a + b\n}}\nlet n: i64 = add(20, 22)\nprint(str(n))\n:save {}\n:quit\n",
        path.display()
    );
    let (code, stdout, stderr) = saddle(&script);
    assert_eq!(code, 0, "stderr: {stderr}\nstdout: {stdout}");
    let saved = std::fs::read_to_string(&path).unwrap();
    assert!(saved.contains("fn add"), "{saved}");
    assert!(saved.contains("fn main() -> !void"), "{saved}");
    let run = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        run.status.success(),
        "{}",
        String::from_utf8_lossy(&run.stderr)
    );
    assert_eq!(String::from_utf8_lossy(&run.stdout), "42\n");
}

#[test]
fn type_defs_reset_and_help() {
    let (code, stdout, stderr) =
        saddle("let n: i64 = 3\n:type n + 1\n:defs\n:reset\n:defs\n:help\n:quit\n");
    assert_eq!(code, 0, "stderr: {stderr}\nstdout: {stdout}");
    assert!(stdout.contains("i64"), "stdout: {stdout}");
    assert!(stdout.contains("let n: i64"), "stdout: {stdout}");
    assert!(stdout.contains(":save"), "stdout: {stdout}");
}

#[test]
fn json_schema_one_object_per_line() {
    let mut child = rodeo()
        .args(["saddle", "--json"])
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped())
        .spawn()
        .unwrap();
    child
        .stdin
        .as_mut()
        .unwrap()
        .write_all(b"let n: i64 = 42\nn\n{\"input\":\"n + 1\"}\nlet n: i64 = true\n:quit\n")
        .unwrap();
    let output = child.wait_with_output().unwrap();
    assert!(
        output.status.success(),
        "{}",
        String::from_utf8_lossy(&output.stderr)
    );
    let stdout = String::from_utf8_lossy(&output.stdout);
    let lines: Vec<&str> = stdout.lines().filter(|l| !l.is_empty()).collect();
    assert_eq!(lines.len(), 4, "stdout: {stdout}");
    for line in &lines {
        assert!(line.starts_with('{') && line.ends_with('}'), "{line}");
        assert!(line.contains("\"ok\":"), "{line}");
        assert!(line.contains("\"value\":"), "{line}");
        assert!(line.contains("\"type\":"), "{line}");
        assert!(line.contains("\"stdout\":"), "{line}");
        assert!(line.contains("\"diagnostics\":"), "{line}");
    }
    assert!(lines[1].contains("\"ok\":true"), "{}", lines[1]);
    assert!(lines[1].contains("\"value\":\"42\""), "{}", lines[1]);
    assert!(lines[1].contains("\"type\":\"i64\""), "{}", lines[1]);
    assert!(lines[2].contains("\"value\":\"43\""), "{}", lines[2]);
    assert!(lines[3].contains("\"ok\":false"), "{}", lines[3]);
    assert!(lines[3].contains("\"fix\":"), "{}", lines[3]);
}

#[test]
fn repl_alias_works() {
    let mut child = rodeo()
        .arg("repl")
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped())
        .spawn()
        .unwrap();
    child
        .stdin
        .as_mut()
        .unwrap()
        .write_all(b"40 + 2\n:quit\n")
        .unwrap();
    let output = child.wait_with_output().unwrap();
    let stdout = String::from_utf8_lossy(&output.stdout);
    assert!(
        output.status.success(),
        "{}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert!(stdout.contains("=> 42 : i64"), "stdout: {stdout}");
}

#[test]
fn result_payload_display_and_snapshot_round_trip() {
    let (code, stdout, stderr) = saddle("let x: !i64 = i64.parse(\"42\")\nx\nx\n:quit\n");
    assert_eq!(code, 0, "stderr: {stderr}\nstdout: {stdout}");
    assert_eq!(
        stdout.matches("Ok(value: 42)").count(),
        2,
        "stdout: {stdout}"
    );
}

#[test]
fn list_display_and_continued_session() {
    let (code, stdout, stderr) = saddle(concat!(
        "fn parts(s: str) -> [str] { return s.split(\",\") }\n",
        "let xs: [i64] = [3, 1, 2]\n",
        "xs\n",
        "let names: [str] = parts(\"b,,a\")\n",
        "names\n",
        "names[0]\n",
        "xs[0] + xs[2]\n",
        "[[\"b\",\"a\"], parts(\"b,,a\")]\n",
        "40 + 2\n:quit\n"
    ));
    assert_eq!(code, 0, "stderr: {stderr}\nstdout: {stdout}");
    assert!(stderr.is_empty(), "{stderr}");
    assert_eq!(
        stdout,
        concat!(
            "=> [3, 1, 2] : [i64]\n",
            "=> [\"b\", \"\", \"a\"] : [str]\n",
            "=> \"b\" : str\n",
            "=> 5 : i64\n",
            "=> [[\"b\", \"a\"], [\"b\", \"\", \"a\"]] : [[str]]\n",
            "=> 42 : i64\n"
        )
    );
}

#[test]
fn json_repl_restores_integer_list_between_inputs() {
    let script = "let xs: [i64] = [1, 2]\nxs[0] + xs[1]\n:quit\n";
    let (code, stdout, stderr) = run_repl(&["repl", "--json"], script);
    assert_eq!(code, 0, "stderr: {stderr}\nstdout: {stdout}");
    assert_eq!(
        stdout,
        concat!(
            "{\"ok\":true,\"value\":null,\"type\":null,\"stdout\":\"\",\"diagnostics\":[]}\n",
            "{\"ok\":true,\"value\":\"3\",\"type\":\"i64\",\"stdout\":\"\",\"diagnostics\":[]}\n"
        )
    );
}
