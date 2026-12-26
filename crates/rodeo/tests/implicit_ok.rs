use std::fs;
use std::process::Command;

fn ride(name: &str, src: &str) -> String {
    let dir = std::env::temp_dir().join("rodeo-implicit-ok");
    fs::create_dir_all(&dir).unwrap();
    let path = dir.join(name);
    fs::write(&path, src).unwrap();
    let output = Command::new(env!("CARGO_BIN_EXE_rodeo"))
        .args(["ride", path.to_str().unwrap()])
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
fn implicit_ok_return_shapes() {
    let out = ride(
        "shapes.rodeo",
        r#"
fn lit() -> !str { return "hi" }
fn concat(a: str, b: str) -> !str { return a + "." + b }
fn call() -> !str { return str(7) }
fn arith() -> !i64 { return 1 + 2 }
fn field() -> !str {
    let e: Error = Error { msg: "m", code: "c" }
    return e.msg
}
fn index() -> !i64 {
    let xs: [i64] = [9]
    return xs[0]
}
fn method() -> !str { return "  hi  ".trim() }
fn explicit() -> !str { return Ok(value: "ok") }
fn voidish() -> !void { return }
fn main() -> !void {
    print(lit()?)
    print(concat("150", "25")?)
    print(call()?)
    print(str(arith()?))
    print(field()?)
    print(str(index()?))
    print(method()?)
    print(explicit()?)
    voidish()?
    print("done")
}
"#,
    );
    assert_eq!(out, "hi\n150.25\n7\n3\nm\n9\nhi\nok\ndone\n");
}

#[test]
fn compact_ok_payloads_preserve_match_and_error_propagation() {
    let out = ride(
        "compact_results.rodeo",
        r#"
struct Entry { label: str, n: i64 }
fn value(s: str) -> !i64 {
    return i64.parse(s)?
}
fn entry() -> !Entry {
    return Entry { label: "item", n: 42 }
}
fn main() -> !void {
    match value("7") {
        Ok(value: i64) => print(str(value)),
        Err(error: Error) => print(error.msg),
    }
    match value("-9") {
        Ok(value: i64) => print(str(value)),
        Err(error: Error) => print(error.msg),
    }
    match value("bad") {
        Ok(value: i64) => print(str(value)),
        Err(error: Error) => print(error.msg),
    }
    let item: Entry = entry()?
    print("{item.label}:{item.n}")
    let strings: ![str] = Ok(value: ["first", "last"])
    let unwrapped: [str] = strings?
    print(unwrapped[1])
}
"#,
    );
    assert_eq!(out, "7\n-9\ninvalid i64\nitem:42\nlast\n");
}
