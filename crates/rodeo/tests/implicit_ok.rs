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
