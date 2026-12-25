use std::fs;
use std::process::Command;
use std::time::Instant;

fn write_records(path: &std::path::Path, n: usize) {
    let mut out = String::from("[\n");
    for i in 0..n {
        if i > 0 {
            out.push_str(",\n");
        }
        out.push_str(&format!(
            "{{\"id\":{i},\"category\":\"cat_{:02}\",\"region\":\"north\",\"score\":{:.2},\"active\":true,\"extra\":\"meta_{:04}\"}}",
            i % 20,
            (i % 401) as f64 * 0.25,
            i % 1000
        ));
    }
    out.push_str("\n]\n");
    fs::write(path, out).unwrap();
}

#[test]
fn json_parse_50k_records_under_generous_bound() {
    let dir = std::env::temp_dir().join("rodeo-json-perf");
    fs::create_dir_all(&dir).unwrap();
    let fixture = dir.join("records.json");
    write_records(&fixture, 50_000);
    let src = dir.join("json.rodeo");
    let bin = dir.join("json.bin");
    fs::write(
        &src,
        format!(
            "struct Record {{ id: i64, category: str, region: str, score: f64, active: bool }}\nfn main() -> !void {{\n    let raw: str = fs.read(\"{}\")?\n    let recs: [Record] = json.parse<[Record]>(raw)?\n    print(str(recs.len()))\n    print(recs[0].category)\n    print(recs[49999].category)\n}}\n",
            fixture.display()
        ),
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
        "50000\ncat_00\ncat_19\n"
    );
    assert!(
        elapsed.as_secs_f64() < 5.0,
        "50k JSON records took {elapsed:?}"
    );
}

#[test]
fn json_parse_escaped_strings_and_extra_fields() {
    let dir = std::env::temp_dir().join("rodeo-json-perf");
    fs::create_dir_all(&dir).unwrap();
    let src = dir.join("escape.rodeo");
    fs::write(
        &src,
        "struct Rec { name: str, n: i64 }\nfn main() -> !void {\n    let raw: str = \"\\{\\\"name\\\":\\\"a\\\\nb\\\",\\\"n\\\":3,\\\"extra\\\":[1,\\{\\\"z\\\":true\\}]\\}\"\n    let rec: Rec = json.parse<Rec>(raw)?\n    print(rec.name)\n    print(str(rec.n))\n    print(str(rec.name.len()))\n}\n",
    )
    .unwrap();
    let output = Command::new(env!("CARGO_BIN_EXE_rodeo"))
        .args(["ride", src.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(String::from_utf8_lossy(&output.stdout), "a\nb\n3\n3\n");
}
