use std::fs;
use std::process::Command;

fn rope(name: &str, src: &str) -> String {
    let dir = std::env::temp_dir().join("rodeo-diag");
    fs::create_dir_all(&dir).unwrap();
    let path = dir.join(name);
    fs::write(&path, src).unwrap();
    let output = Command::new(env!("CARGO_BIN_EXE_rodeo"))
        .args(["rope", path.to_str().unwrap()])
        .output()
        .unwrap();
    String::from_utf8_lossy(&output.stderr).into_owned()
}

#[test]
fn unknown_stdlib_member_suggests_read() {
    let err = rope(
        "stdlib.rodeo",
        "fn main() -> !void {\n    let body: str = fs.read_text(\"x\")?\n    print(body)\n}\n",
    );
    assert!(
        err.contains("unknown stdlib member `fs.read_text`"),
        "{err}"
    );
    assert!(err.contains("did you mean `fs.read`"), "{err}");
    assert_eq!(err.matches("unknown name `fs`").count(), 0, "{err}");
}

#[test]
fn misspelled_print_suggests_print() {
    let err = rope("print.rodeo", "fn main() -> !void {\n    prnt(\"hi\")\n}\n");
    assert!(err.contains("did you mean `print`"), "{err}");
}

#[test]
fn type_mismatch_fix_does_not_repeat_binding_type() {
    let err = rope(
        "mismatch.rodeo",
        "fn main() -> !void {\n    let n: i64 = \"hello\"\n    print(str(n))\n}\n",
    );
    assert!(
        err.contains("convert the value with `i64.parse(...)`"),
        "{err}"
    );
    assert!(err.contains("change the declared type to `str`"), "{err}");
}

#[test]
fn unclosed_brace_is_reported_once() {
    let err = rope(
        "brace2.rodeo",
        "fn main() -> !void {\n    if true {\n        print(\"a\")\n",
    );
    assert_eq!(
        err.matches("expected `}` to close block").count(),
        1,
        "{err}"
    );
}

#[test]
fn unclosed_brace_fix_uses_character() {
    let err = rope("brace.rodeo", "fn main() -> !void {\n    print(\"hi\")\n");
    assert!(err.contains("insert `}`"), "{err}");
    assert!(!err.contains("RBrace"), "{err}");
}

#[test]
fn bare_task_handle_asks_for_type_arg() {
    let err = rope(
        "handle.rodeo",
        "fn double(n: i64) -> i64 {\n    return n * 2\n}\nfn main() -> void {\n    let h: task.Handle = task.spawn(double, 21)\n    print(str(task.join(h)))\n}\n",
    );
    assert!(
        err.contains("task.Handle needs its result type, e.g. task.Handle<i64>"),
        "{err}"
    );
    assert!(!err.contains("<unknown>"), "{err}");
    assert!(
        err.contains("change the declared type to `task.Handle<i64>`"),
        "{err}"
    );
    assert!(
        !err.contains("convert the binding to `task.Handle`"),
        "{err}"
    );
}

#[test]
fn ok_value_void_names_the_fix() {
    let err = rope(
        "okvoid.rodeo",
        "fn main() -> !void {\n    return Ok(value: void)\n}\n",
    );
    assert!(
        err.contains("`void` is not a value, so `Ok(value: void)` is invalid"),
        "{err}"
    );
    assert!(
        err.contains(
            "a `!void` function succeeds with `return` or by reaching the end of the body"
        ),
        "{err}"
    );
}

#[test]
fn remainder_on_f64_is_a_type_error() {
    let err = rope(
        "f64rem.rodeo",
        "fn main() -> void {\n    print(str(3.0 % 1.0))\n}\n",
    );
    assert!(err.contains("cannot apply `%` to f64 and f64"), "{err}");
    assert!(err.contains("use i64 operands"), "{err}");
    assert!(!err.contains("matching i64 or f64"), "{err}");
}

#[test]
fn unknown_method_says_no_method() {
    let err = rope(
        "method.rodeo",
        "fn main() -> !void {\n    let xs: [i64] = [1]\n    xs.append(2)\n}\n",
    );
    assert!(err.contains("has no method `append`"), "{err}");
    assert!(!err.contains("has no field `append`"), "{err}");
}

#[test]
fn match_expression_names_the_statement_fix() {
    let err = rope("match-expr.rodeo", "fn main() -> void {\n    let n: i64 = match true { true => 1, false => 0 }\n    print(str(n))\n}\n");
    assert!(
        err.contains("`match` is a statement, not an expression"),
        "{err}"
    );
    assert!(err.contains("declare a typed mutable binding"), "{err}");
    assert!(!err.contains("at the top level"), "{err}");
}

#[test]
fn unbraced_loop_control_names_the_match_arm_fix() {
    for keyword in ["continue", "break"] {
        let err = rope(&format!("match-{keyword}.rodeo"), &format!("fn main() -> void {{\n    for i: i64 in 0..4 {{\n        match i == 1 {{\n            true => {keyword},\n            false => print(str(i)),\n        }}\n    }}\n}}\n"));
        assert!(
            err.contains(&format!("`{keyword}` needs a block in a match arm")),
            "{err}"
        );
        assert!(
            err.contains(&format!("write `=> {{ {keyword} }}`")),
            "{err}"
        );
        assert_eq!(err.matches("error[E0163]").count(), 1, "{err}");
    }
}
