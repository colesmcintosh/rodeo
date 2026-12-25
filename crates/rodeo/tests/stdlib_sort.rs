use std::fs;
use std::process::Command;

fn ride(name: &str, src: &str) -> std::process::Output {
    let dir = std::env::temp_dir().join("rodeo-stdlib-sort");
    fs::create_dir_all(&dir).unwrap();
    let path = dir.join(name);
    fs::write(&path, src).unwrap();
    Command::new(env!("CARGO_BIN_EXE_rodeo"))
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap()
}

#[test]
fn sort_join_and_fmt() {
    let output = ride(
        "sort.rodeo",
        r#"
fn key_len(s: str) -> i64 {
    return s.len()
}

fn main() -> !void {
    var nums: [i64] = [3, 1, 2]
    nums.sort()
    print(str(nums[0]) + str(nums[1]) + str(nums[2]))
    var words: [str] = ["bbb", "a", "cc"]
    words.sort_by(key_len)
    print(words.join(","))
    let n: f64 = 3.14159
    print(n.fmt(2))
}
"#,
    );
    assert!(
        output.status.success(),
        "{}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(
        String::from_utf8_lossy(&output.stdout),
        "123\na,cc,bbb\n3.14\n"
    );
}

#[test]
fn type_name_used_as_value_suggests_conversion() {
    let output = ride(
        "typename.rodeo",
        "fn main() -> void {\n    print(str(i64))\n}\n",
    );
    assert!(!output.status.success());
    let err = String::from_utf8_lossy(&output.stderr);
    assert!(err.contains("i64 is a type, not a value"), "{err}");
    assert!(err.contains("i64.parse"), "{err}");
}
