use std::fs;
use std::process::Command;
use std::time::Instant;

#[test]
fn map_1e6_inserts_and_lookups_under_a_second() {
    let dir = std::env::temp_dir().join("rodeo-map-perf");
    fs::create_dir_all(&dir).unwrap();
    let src = dir.join("map.rodeo");
    let bin = dir.join("map.bin");
    fs::write(
        &src,
        "fn main() -> !void {\n    var m: {i64: i64} = {}\n    for i: i64 in 0..1000000 {\n        m.set(i, i)\n    }\n    var total: i64 = 0\n    for i: i64 in 0..1000000 {\n        total = total + m[i]\n    }\n    print(str(m.len()))\n    print(str(total))\n}\n",
    )
    .unwrap();
    let brand = Command::new(env!("CARGO_BIN_EXE_rodeo"))
        .args(["brand", src.to_str().unwrap(), "-o", bin.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        brand.status.success(),
        "brand failed: {}",
        String::from_utf8_lossy(&brand.stderr)
    );
    let start = Instant::now();
    let output = Command::new(&bin).output().unwrap();
    let elapsed = start.elapsed();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(
        String::from_utf8_lossy(&output.stdout),
        "1000000\n499999500000\n"
    );
    assert!(
        elapsed.as_secs_f64() < 1.0,
        "1e6 map inserts+lookups took {elapsed:?}"
    );
}
