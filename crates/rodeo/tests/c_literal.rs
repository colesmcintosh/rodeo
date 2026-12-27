//! Temporary oracle for C snapshot restoration. The synthetic outer struct
//! lets both implementations resolve the same field type from declarations.
use rodeo::snap::{literal_of, read_snapshot, SnapVal};
use rodeo::types::Ty;
use std::fs;
use std::io::Write;
use std::path::Path;
use std::process::{Command, Stdio};

fn compare(probe: &Path, data: &[u8], name: &str, ty: &str, declarations: &str) {
    let source = format!("struct Fixture {{ value: {ty} }}\n{declarations}");
    let lexed = rodeo::lexer::lex("test", &source);
    assert!(lexed.diagnostics.is_empty());
    let parsed = rodeo::parser::parse("test", lexed.tokens);
    assert!(parsed.diagnostics.is_empty(), "{source}");
    let (status, expected) = match read_snapshot(data) {
        Err(message) => (2, message),
        Ok(bindings) => {
            let (_, value) = bindings.into_iter().find(|(n, _)| n == name).unwrap();
            let wrapper = SnapVal::Struct {
                name: String::new(),
                fields: vec![("value".into(), value)],
            };
            let ty = Ty::Struct("Fixture".into());
            match literal_of(&wrapper, &ty, &parsed.program.items) {
                Ok(text) => (0, text),
                Err(message) => (1, message),
            }
        }
    };
    let mut child = Command::new(probe)
        .arg(&source)
        .arg(name)
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .spawn()
        .unwrap();
    child.stdin.take().unwrap().write_all(data).unwrap();
    let output = child.wait_with_output().unwrap();
    assert_eq!(output.status.code(), Some(status), "{source} {data:?}");
    assert_eq!(output.stdout, expected.as_bytes(), "{source} {data:?}");
}

fn string(s: &str) -> Vec<u8> {
    let mut bytes = (s.len() as u32).to_le_bytes().to_vec();
    bytes.extend_from_slice(s.as_bytes());
    bytes
}

fn record(tag: u8, name: &str, fields: &[(&str, &[u8])]) -> Vec<u8> {
    let mut bytes = vec![tag];
    bytes.extend(string(name));
    bytes.extend((fields.len() as u32).to_le_bytes());
    for (field, val) in fields {
        bytes.extend(string(field));
        bytes.extend_from_slice(val);
    }
    bytes
}

#[test]
fn c_literals_match_reference() {
    let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("../../compiler");
    let now = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .unwrap()
        .as_nanos();
    let work = std::env::temp_dir().join(format!("rodeo-literal-{}-{now}", std::process::id()));
    fs::create_dir(&work).unwrap();
    let cc = std::env::var_os("CC").unwrap_or_else(|| "cc".into());
    let build = |test: &str, name: &str| {
        let binary = work.join(name);
        let status = Command::new(&cc)
            .current_dir(&root)
            .args(["-std=c11", "-Wall", "-Wextra", "-Wpedantic", "-Werror"])
            .args(["lexer.c", "expr.c", "block.c", "program.c", "fmt.c"])
            .args(["snap.c", "types.c", "literal.c", test, "-o"])
            .arg(&binary)
            .status()
            .unwrap();
        assert!(status.success());
        binary
    };
    let tests = build("tests/literal.c", "test");
    assert!(Command::new(tests).status().unwrap().success());
    let probe = build("tests/literal_probe.c", "probe");
    let check = |ty: &str, bytes: &[u8]| {
        let mut data = b"RDSN\x01\0\0\0\x01\0\0\0x".to_vec();
        data.extend_from_slice(bytes);
        let declarations =
            "enum E { A B(msg: str) C(n: i64, flag: bool) } struct Row { v: [{str: !E}] }";
        compare(&probe, &data, "x", ty, declarations);
    };
    // Nonfinite values intentionally use parseable restore expressions.
    // The C tests exercise their bitwise round trips and rejection paths.
    for number in [
        -0.0,
        f64::from_bits(0xc30c6bf526340002),
        f64::from_bits(1),
        f64::MAX,
    ] {
        let mut bytes = vec![2];
        bytes.extend(number.to_le_bytes());
        check("f64", &bytes);
    }
    let mut text = vec![4];
    text.extend(string("🐴{} \0\u{1}\u{2}\n\r\t\"\\"));
    let int = b"\x01\xff\xff\xff\xff\xff\xff\xff\xff";
    let flag = b"\x03\xfe";
    check("str", &text);
    check("Duration", b"\x05\xef\xff\xff\xff\xff\xff\xff\xff");
    check("E", &record(9, "B", &[("payload", &text)]));
    check("E", &record(9, "C", &[("flag", flag), ("n", int)]));
    check("E", &record(9, "C", &[("flag", flag)]));
    check("E", &record(9, "Unknown", &[("flag", flag)]));
    check("E", &record(9, "A", &[]));
    check("Error", &record(8, "ignored", &[("msg", &text)]));
    check("!i64", &record(11, "Error", &[("code", &text)]));
    check("!i64", &record(8, "Error", &[("code", &text)]));
    check(
        "fs.Entry",
        &record(8, "", &[("is_dir", flag), ("size", int)]),
    );
    check("proc.Output", &record(8, "", &[("stderr", &text)]));
    check("http.Response", &record(8, "", &[("ok", flag)]));
    check("Row", &record(8, "", &[("missing", &text)]));
    let mut nested = b"\x06\x01\0\0\0\x07\x01\0\0\0\x01".to_vec();
    nested.extend(string("k}"));
    nested.push(10);
    nested.extend(record(9, "B", &[("payload", &text)]));
    check("Row", &record(8, "", &[("v", &nested)]));
    check("[{i64: !E}]", &nested);
    check("task.Handle<i64>", b"\xff");
    check("void", &[0]);
    check("{str: ![task.Handle]}", &[0]);
    check("str", b"\x04\x01\0\0\0\xff");
    check("i64", &[1]);
    fs::remove_dir_all(work).unwrap();
}
