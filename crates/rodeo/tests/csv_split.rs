use std::fs;
use std::process::Command;

fn ride(name: &str, src: &str) -> std::process::Output {
    let dir = std::env::temp_dir().join("rodeo-csv-split");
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
fn split_helpers_scan_one_byte_separators_inline() {
    let header = include_str!("../runtime/rodeo_rt.h");
    assert!(
        header.contains("static inline RdVal rd_str_split("),
        "CSV field splits should inline the runtime helper"
    );
    assert!(
        header.contains("static inline RdVal rd_str_split_local("),
        "indexed CSV splits should inline the local helper"
    );
    assert!(
        header.contains("memchr("),
        "one-byte separators should scan with memchr"
    );
}

#[test]
fn split_and_lines_pin_csv_edge_cases() {
    let src = r#"
fn dump(label: str, parts: [str]) -> void {
    print("{label} {parts.len()}")
    for part: str in parts {
        print("[{part}]")
    }
}

fn main() -> !void {
    dump("quoted", "\"hello, world\",plain".split(","))
    dump("empty", ",a,,".split(","))
    dump("only-seps", ",,,".split(","))
    dump("no-sep", "plain".split(","))
    dump("empty-sep", "ab".split(""))
    dump("multi", "a::b::::c".split("::"))
    dump("overlap", "aaa".split("aa"))
    dump("utf8", "a→b→".split("→"))

    let crlf: str = "a,b\r\nc,d\r\n"
    dump("crlf-lines", crlf.lines())
    dump("crlf-fields", crlf.lines()[0].split(","))

    let quoted_nl: str = "\"left\nright\",tail\n"
    dump("quoted-nl-lines", quoted_nl.lines())
    dump("quoted-nl-fields", quoted_nl.lines()[1].split(","))

    print("stream")
    for line: str in "\"a,b\"\r\n\r\nx,,y\n".lines() {
        print("line[{line}]")
        for field: str in line.split(",") {
            print("field[{field}]")
        }
    }
}
"#;
    assert_eq!(
        stdout_ok(&ride("csv-edges.rodeo", src)),
        "\
quoted 3
[\"hello]
[ world\"]
[plain]
empty 4
[]
[a]
[]
[]
only-seps 4
[]
[]
[]
[]
no-sep 1
[plain]
empty-sep 1
[ab]
multi 4
[a]
[b]
[]
[c]
overlap 2
[]
[a]
utf8 3
[a]
[b]
[]
crlf-lines 2
[a,b\r]
[c,d\r]
crlf-fields 2
[a]
[b\r]
quoted-nl-lines 2
[\"left]
[right\",tail]
quoted-nl-fields 2
[right\"]
[tail]
stream
line[\"a,b\"\r]
field[\"a]
field[b\"\r]
line[\r]
field[\r]
line[x,,y]
field[x]
field[]
field[y]
"
    );
}
