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
fn plain_sort_handles_split_storage_and_aliases() {
    let output = ride(
        "split-sort.rodeo",
        r#"
fn main() -> void {
    let original: str = "z,ab,,a,é,a"
    let parts: [str] = original.split(",")
    let alias: [str] = parts
    parts.sort()
    print(alias[1])
    alias[0] = "b"
    alias.sort()
    print(parts.join(":"))
    print(original)
    let rows: [str] = "z\na\n".lines()
    rows.sort()
    print(rows.join(":"))
}
"#,
    );
    assert!(output.status.success(), "{output:?}");
    assert!(output.stderr.is_empty());
    assert_eq!(
        output.stdout,
        "a\na:a:ab:b:z:é\nz,ab,,a,é,a\na:z\n".as_bytes()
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

#[test]
fn cached_keys_preserve_aliases_ties_and_borrowed_strings() {
    let src = r#"
struct Row { name: str, rank: i64 }
fn by_name(r: Row) -> str { return r.name }
fn by_rank(r: Row) -> str { return "{10 - r.rank}|group-priority" }
fn main() -> void {
    var name: str = "b"
    name = name + "orrowed"
    let rows: [Row] = [
        Row { name: "d", rank: 1 },
        Row { name: name, rank: 2 },
        Row { name: "a", rank: 1 },
        Row { name: "c", rank: 2 },
    ]
    let alias: [Row] = rows
    rows.sort_by(by_name)
    rows.sort_by(by_rank)
    rows.sort_by(by_rank)
    for row: Row in alias {
        print(row.name)
    }
}
"#;
    let (diagnostics, program) = rodeo::check::compile_check("ties.rodeo", src);
    assert!(diagnostics.is_empty(), "{diagnostics:?}");
    let generated = rodeo::codegen::emit_c(&program);
    assert_eq!(generated.matches("rd_list_sort_by_cached(").count(), 3);
    let output = ride("ties.rodeo", src);
    assert!(output.status.success(), "{output:?}");
    assert_eq!(output.stdout, b"borrowed\nc\na\nd\n");
}

#[test]
fn sort_by_keeps_effectful_interpolation_calls_in_order() {
    let src = r#"
fn trace(n: i64) -> i64 {
    print(str(n))
    return n
}
fn key(n: i64) -> str { return "k{n * 0}-{trace(n)}" }
fn main() -> void {
    let xs: [i64] = [3, 2, 1]
    xs.sort_by(key)
    print("{xs[0]}{xs[1]}{xs[2]}")
}
"#;
    let output = ride("effects.rodeo", src);
    assert!(output.status.success(), "{output:?}");
    assert_eq!(output.stdout, b"2\n3\n1\n3\n2\n123\n");
}

#[test]
fn sort_by_preserves_first_error_and_skips_short_lists() {
    let src = r#"
fn key(n: i64) -> i64 { return 10 / n + (n + 9223372036854775807) }
fn main() -> void {
    let empty: [i64] = []
    let one: [i64] = [0]
    empty.sort_by(key)
    one.sort_by(key)
    let xs: [i64] = [0, 1]
    xs.sort_by(key)
}
"#;
    let output = ride("error-order.rodeo", src);
    assert_eq!(output.status.code(), Some(1), "{output:?}");
    assert_eq!(output.stderr, b"error: integer overflow\n");
}

#[test]
fn sort_by_rejects_unsafe_cache_candidates() {
    let src = r#"
fn raw(x: f64) -> f64 { return x }
fn append(x: str) -> str { return "{(x)}!" }
fn mutate(xs: [i64]) -> i64 {
    xs.push(1)
    return xs.len()
}
fn main() -> void {
    let floats: [f64] = []
    let strings: [str] = []
    let shared: [i64] = []
    let lists: [[i64]] = [shared, shared, shared]
    floats.sort_by(raw)
    strings.sort_by(append)
    lists.sort_by(mutate)
    print(str(shared.len()))
}
"#;
    let (diagnostics, program) = rodeo::check::compile_check("uncached.rodeo", src);
    assert!(diagnostics.is_empty(), "{diagnostics:?}");
    let generated = rodeo::codegen::emit_c(&program);
    assert_eq!(generated.matches("rd_list_sort_by(").count(), 3);
    let output = ride("uncached.rodeo", src);
    assert!(output.status.success(), "{output:?}");
    assert_eq!(output.stdout, b"5\n");
}

#[test]
fn sort_by_falls_back_when_bindings_shadow_cached_helper() {
    let src = r#"
fn key(x: i64) -> i64 { return x }
fn probe(rd_list_sort_by_cached: str) -> void {
    let xs: [i64] = [2, 1]
    xs.sort_by(key)
    print("{rd_list_sort_by_cached} {xs[0]}")
}
fn nested() -> void {
    let xs: [i64] = [4, 3]
    match i64.parse("1") {
        Ok(rd_list_sort_by_cached: i64) => xs.sort_by(key),
        Err(e: Error) => print(e.msg),
    }
    print(str(xs[0]))
}
fn loop_binding() -> void {
    let xs: [i64] = [5, 4]
    for rd_list_sort_by_cached: str in ["loop"] {
        xs.sort_by(key)
        print("{rd_list_sort_by_cached} {xs[0]}")
    }
}
fn main() -> void {
    loop_binding()
    let rd_list_sort_by_cached: str = "local"
    let xs: [i64] = [3, 2]
    xs.sort_by(key)
    print("{rd_list_sort_by_cached} {xs[0]}")
    probe("param")
    nested()
}
"#;
    let output = ride("shadowed.rodeo", src);
    assert!(output.status.success(), "{output:?}");
    assert_eq!(output.stdout, b"loop 4\nlocal 2\nparam 1\n3\n");
}
