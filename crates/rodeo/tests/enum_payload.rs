use std::fs;
use std::process::Command;

#[test]
fn multi_field_enum_payload_constructs_and_matches() {
    let dir = std::env::temp_dir().join("rodeo-enum-payload");
    fs::create_dir_all(&dir).unwrap();
    let path = dir.join("rect.rodeo");
    fs::write(
        &path,
        r#"
enum Shape { Point, Rect(width: f64, height: f64) }

fn area(s: Shape) -> f64 {
    match s {
        Point => return 0.0,
        Rect(width: f64, height: f64) => return width * height,
    }
}

fn main() -> !void {
    let r: Shape = Rect(width: 2.0, height: 3.0)
    print(str(area(r)))
    print(str(area(Point)))
}
"#,
    )
    .unwrap();
    let output = Command::new(env!("CARGO_BIN_EXE_rodeo"))
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "{}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(String::from_utf8_lossy(&output.stdout), "6\n0\n");
}
