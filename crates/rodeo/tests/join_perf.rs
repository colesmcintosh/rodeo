use std::fs;
use std::process::Command;
use std::time::Instant;

fn brand_and_run(name: &str, src: &str) -> (std::process::Output, std::time::Duration) {
    let dir = std::env::temp_dir().join("rodeo-join-perf");
    fs::create_dir_all(&dir).unwrap();
    let src_path = dir.join(format!("{name}.rodeo"));
    let bin = dir.join(format!("{name}.bin"));
    fs::write(&src_path, src).unwrap();
    let brand = Command::new(env!("CARGO_BIN_EXE_rodeo"))
        .args([
            "brand",
            src_path.to_str().unwrap(),
            "-o",
            bin.to_str().unwrap(),
        ])
        .output()
        .unwrap();
    assert!(
        brand.status.success(),
        "brand failed: {}",
        String::from_utf8_lossy(&brand.stderr)
    );
    let start = Instant::now();
    let output = Command::new(&bin).output().unwrap();
    (output, start.elapsed())
}

#[test]
fn join_preserves_empty_parts_and_separators() {
    let (output, _) = brand_and_run(
        "join_cases",
        r#"
fn main() -> !void {
    let empty: [str] = []
    print("[" + empty.join(",") + "]")
    print(["solo"].join(","))
    print(["a", "", "b"].join("-"))
    print(["a", "b", "c"].join(""))
    print("x,,y".split(",").join("|"))
}
"#,
    );
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(
        String::from_utf8_lossy(&output.stdout),
        "[]\nsolo\na--b\nabc\nx||y\n"
    );
}

#[test]
fn join_20k_parts_under_a_second() {
    let (output, elapsed) = brand_and_run(
        "join20k",
        r#"
fn main() -> !void {
    var parts: [str] = []
    for i: i64 in 0..20000 {
        parts.push("abcdefghij")
    }
    let joined: str = parts.join(",")
    print(str(joined.len()))
    print(joined.slice(0, 11))
    print(joined.slice(joined.len() - 10, joined.len()))
}
"#,
    );
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(
        String::from_utf8_lossy(&output.stdout),
        "219999\nabcdefghij,\nabcdefghij\n"
    );
    assert!(
        elapsed.as_secs_f64() < 1.0,
        "joining 20k strings took {elapsed:?}"
    );
}
