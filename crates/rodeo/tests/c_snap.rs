//! Temporary differential oracle for the C11 snapshot decoder.
use rodeo::snap::{read_snapshot, SnapKey, SnapVal};
use std::fmt::Write as _;
use std::fs;
use std::io::Write as _;
use std::path::Path;
use std::process::{Command, Stdio};

fn text(out: &mut String, s: &str) {
    write!(out, "{}:{s}", s.len()).unwrap();
}

fn fields(out: &mut String, pairs: &[(String, SnapVal)]) {
    write!(out, "{} ", pairs.len()).unwrap();
    for (name, val) in pairs {
        text(out, name);
        value(out, val);
    }
}

fn value(out: &mut String, val: &SnapVal) {
    use SnapVal::*;
    match val {
        Void => out.push_str("0 "),
        I64(n) => write!(out, "1 {n} ").unwrap(),
        F64(n) => write!(out, "2 {:016x} ", n.to_bits()).unwrap(),
        Bool(b) => write!(out, "3 {} ", u8::from(*b)).unwrap(),
        Str(s) => {
            out.push_str("4 ");
            text(out, s);
        }
        Dur(n) => write!(out, "5 {n} ").unwrap(),
        List(items) => {
            write!(out, "6 {} ", items.len()).unwrap();
            for item in items {
                value(out, item);
            }
        }
        Map(pairs) => {
            write!(out, "7 {} ", pairs.len()).unwrap();
            for (key, item) in pairs {
                match key {
                    SnapKey::Str(s) => {
                        out.push('s');
                        text(out, s);
                    }
                    SnapKey::I64(n) => write!(out, "i{n} ").unwrap(),
                }
                value(out, item);
            }
        }
        Struct { name, fields: f } => {
            out.push_str("8 ");
            text(out, name);
            fields(out, f);
        }
        Enum { name, fields: f } => {
            out.push_str("9 ");
            text(out, name);
            fields(out, f);
        }
        Ok(inner) => {
            out.push_str("10 ");
            value(out, inner);
        }
        Err(inner) => {
            out.push_str("11 ");
            value(out, inner);
        }
        Other => out.push_str("12 "),
    }
}

fn compare(probe: &Path, bytes: &[u8]) {
    let mut child = Command::new(probe)
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .spawn()
        .unwrap();
    child.stdin.take().unwrap().write_all(bytes).unwrap();
    let output = child.wait_with_output().unwrap();
    let mut expected = String::new();
    let status = match read_snapshot(bytes) {
        Ok(bindings) => {
            fields(&mut expected, &bindings);
            0
        }
        Err(message) => {
            expected = message;
            1
        }
    };
    assert_eq!(output.status.code(), Some(status), "{bytes:?}");
    assert_eq!(output.stdout, expected.as_bytes(), "{bytes:?}");
}

#[test]
fn c_snapshots_match_reference() {
    let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("../../compiler");
    let now = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .unwrap()
        .as_nanos();
    let work = std::env::temp_dir().join(format!("rodeo-snap-{}-{now}", std::process::id()));
    fs::create_dir(&work).unwrap();
    let cc = std::env::var_os("CC").unwrap_or_else(|| "cc".into());
    let build = |args: &[&str], name: &str| {
        let binary = work.join(name);
        let status = Command::new(&cc)
            .current_dir(&root)
            .arg("-std=c11")
            .args(args)
            .arg("-o")
            .arg(&binary)
            .status()
            .unwrap();
        assert!(status.success());
        binary
    };
    let tests = build(&["snap.c", "tests/snap.c"], "tests");
    assert!(Command::new(tests).status().unwrap().success());
    let probe = build(&["snap.c", "tests/snap_dump.c"], "probe");
    let writer = build(
        &[
            "tests/snap_writer.c",
            "../crates/rodeo/runtime/rodeo_rt.c",
            "-pthread",
            "-lm",
        ],
        "writer",
    );
    let file = work.join("snap.bin");
    assert!(Command::new(writer).arg(&file).status().unwrap().success());
    let mut bytes = fs::read(file).unwrap();
    assert_eq!(read_snapshot(&bytes).unwrap().len(), 3);
    for end in 0..=bytes.len() {
        compare(&probe, &bytes[..end]);
    }
    bytes.extend_from_slice(b"ignored\xff");
    compare(&probe, &bytes);
    compare(&probe, b"bad!");
    compare(&probe, b"RDSN\xff\xff\xff\xff");
    for payload in [
        &b"\x03\xff"[..],
        b"\x02\x01\0\0\0\0\0\xf8\x7f",
        b"\x04\x03\0\0\0\xed\xa0\x80",
        b"\x04\x02\0\0\0\xff",
        b"\x06\xff\xff\xff\xff\x04\x01\0\0\0\x80",
        b"\x07\x01\0\0\0\xff\0\0\0\0\xfe",
        b"\x0a\x0b\0\0\0\0\0\0\0\0",
        b"\xff",
    ] {
        let mut input = b"RDSN\x01\0\0\0\0\0\0\0".to_vec();
        input.extend_from_slice(payload);
        compare(&probe, &input);
    }
    fs::remove_dir_all(work).unwrap();
}
