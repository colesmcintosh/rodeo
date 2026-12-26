use std::fs;
use std::process::Command;

fn ride(name: &str, src: &str) -> String {
    let dir = std::env::temp_dir().join("rodeo-result-values");
    fs::create_dir_all(&dir).unwrap();
    let path = dir.join(name);
    fs::write(&path, src).unwrap();
    let output = Command::new(env!("CARGO_BIN_EXE_rodeo"))
        .arg("ride")
        .arg(path)
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    String::from_utf8_lossy(&output.stdout).into_owned()
}

#[test]
fn scalar_result_locals_preserve_tags_and_payloads() {
    let out = ride(
        "locals.rodeo",
        r#"
fn parse(s: str) -> !i64 {
    let parsed: !i64 = i64.parse(s)
    return parsed? + 1
}
fn main() -> !void {
    let parsed: !i64 = i64.parse("7")
    match parsed {
        Ok(value: i64) => print(str(value)),
        Err(error: Error) => print(error.msg),
    }
    var result: !i64 = parse("8")
    print(str(result?))
    result = parse("bad")
    match result {
        Ok(value: i64) => print(str(value)),
        Err(error: Error) => print(error.msg),
    }
    let fraction: !f64 = Ok(value: 1.5)
    let flag: !bool = Ok(value: true)
    print(str(fraction?))
    print(str(flag?))
}
"#,
    );
    assert_eq!(out, "7\n9\ninvalid i64\n1.5\ntrue\n");
}

#[test]
fn result_parameters_and_list_elements_keep_both_variants() {
    let out = ride(
        "lists.rodeo",
        r#"
fn show(parsed: !i64) -> void {
    match parsed {
        Ok(value: i64) => print(str(value)),
        Err(error: Error) => print(error.msg),
    }
}
fn main() -> !void {
    let values: [!i64] = [i64.parse("12"), i64.parse("bad")]
    show(values[0])
    show(values[1])
    let more: [!i64] = []
    more.push(i64.parse("bad"))
    more.push(i64.parse("-3"))
    for item: !i64 in more {
        show(item)
    }
}
"#,
    );
    assert_eq!(out, "12\ninvalid i64\ninvalid i64\n-3\n");
}
