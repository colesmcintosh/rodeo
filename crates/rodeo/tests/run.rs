use std::fs;
use std::process::Command;

fn rodeo() -> Command {
    Command::new(env!("CARGO_BIN_EXE_rodeo"))
}

fn write_src(name: &str, src: &str) -> std::path::PathBuf {
    let dir = std::env::temp_dir().join("rodeo-e2e");
    fs::create_dir_all(&dir).unwrap();
    let path = dir.join(name);
    fs::write(&path, src).unwrap();
    path
}

#[test]
fn ride_boxed_integer_overflow() {
    // Indexing keeps the operands boxed. Construct i64::MIN without an
    // out-of-range positive integer literal.
    for (expr, error) in [
        ("-xs[0]", "integer overflow"),
        ("xs[0] / -1", "integer overflow"),
        ("xs[0] % -1", "integer overflow"),
        ("xs[0] / 0", "division by zero"),
        ("xs[0] % 0", "division by zero"),
    ] {
        let src = format!(
            "fn main() -> void {{
    let xs: [i64] = [-9223372036854775807 - 1]
    print(str({expr}))
}}
"
        );
        let path = write_src("boxed_overflow.rodeo", &src);
        let output = rodeo().arg("ride").arg(path).output().unwrap();
        assert_eq!(output.status.code(), Some(1), "{expr}");
        assert!(output.stdout.is_empty(), "{expr}");
        let expected = format!("error: {error}\n");
        assert_eq!(output.stderr, expected.as_bytes(), "{expr}");
    }
}

#[test]
fn ride_map_updates_preserve_order_aliases_and_eager_defaults() {
    // The first four strings collide in the initial eight buckets. Insert
    // through growth, then update with equal keys from different slices.
    let src = r#"
fn seed(m: {str: i64}, k: str) -> i64 {
    m.set(k, 40)
    return 0
}

fn main() -> void {
    let m: {str: i64} = {}
    let alias: {str: i64} = m
    let delta: i64 = 2
    for k: str in "a i q y b c d a i".split(" ") {
        m.set(k, m.get_or(k, 1) + delta)
    }
    for k: str in alias.keys() {
        print("{k} {alias[k]}")
    }
    let k: str = "a"
    let other: str = "z"
    m.set(k, m.get_or(k, seed(alias, k)) + 2)
    m.set(other, m.get_or(k, 0) - 3)
    let ints: {i64: i64} = {}
    for i: i64 in 0..50 {
        ints.set(i, ints.get_or(i, 5) * delta)
        ints.set(i, ints.get_or(i, 0) - i)
    }
    print("{m[k]} {m[other]} {ints[49]} {ints.len()}")
}
"#;
    let path = write_src("map_update.rodeo", src);
    let output = rodeo().arg("ride").arg(path).output().unwrap();
    assert!(
        output.status.success(),
        "{}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(
        output.stdout,
        b"a 5\ni 5\nq 3\ny 3\nb 3\nc 3\nd 3\n42 39 -39 50\n"
    );
}

#[test]
fn map_update_requires_matching_bindings_and_a_simple_operand() {
    let src = r#"
fn next() -> i64 { return 1 }

fn main() -> void {
    let m: {i64: i64} = {}
    let n: {i64: i64} = {}
    let k: i64 = 1
    let j: i64 = 2
    m.set(k, m.get_or(k, 0) + 1)
    m.set(j, m.get_or(k, 0) + 1)
    m.set(k, n.get_or(k, 0) + 1)
    m.set(next(), m.get_or(next(), 0) + 1)
    m.set(k, m.get_or(k, 0) + next())
    let flags: {i64: bool} = {}
    flags.set(k, flags.get_or(k, false) || true)
    let env: {str: str} = {}
    let key: str = "key"
    let suffix: str = "!"
    env.set(key, env.get_or(key, "default") + suffix)
    let rd_map_update: {i64: i64} = {}
    rd_map_update.set(k, rd_map_update.get_or(k, 0) + 1)
}
"#;
    let (errors, program) = rodeo::check::compile_check("map_update.rodeo", src);
    assert!(errors.is_empty(), "{errors:?}");
    let c = rodeo::codegen::emit_c(&program);
    assert_eq!(c.matches("rd_map_update(").count(), 1);
    assert_eq!(c.matches("rd_map_get_or(").count(), 6);
    assert_eq!(c.matches("rd_env_get_or(").count(), 1);
}

#[test]
fn ride_hello() {
    let path = write_src(
        "hello.rodeo",
        "fn main() -> !void {\n    print(\"hello\")\n}\n",
    );
    let output = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(String::from_utf8_lossy(&output.stdout), "hello\n");
}

#[test]
fn ride_preserves_script_arguments() {
    let path = write_src(
        "args.rodeo",
        "fn main() -> !void {\n    for arg: str in env.args() { print(arg) }\n}\n",
    );
    for cmd in ["ride", "run"] {
        let output = rodeo()
            .arg(cmd)
            .arg(&path)
            .args(["--", "--help", "--", "-h", "", "two words"])
            .output()
            .unwrap();
        assert!(output.status.success(), "{:?}", output.stderr);
        assert_eq!(
            String::from_utf8_lossy(&output.stdout),
            "--help\n--\n-h\n\ntwo words\n"
        );
        let output = rodeo()
            .arg(cmd)
            .arg(&path)
            .args(["--help", "--"])
            .output()
            .unwrap();
        assert!(output.status.success(), "{:?}", output.stderr);
        assert_eq!(String::from_utf8_lossy(&output.stdout), "--help\n--\n");
    }
}

#[test]
fn ride_arithmetic_and_loop() {
    let path = write_src(
        "sum.rodeo",
        "fn main() -> !void {\n    var total: i64 = 0\n    for i: i64 in 0..4 {\n        total = total + i\n    }\n    print(str(total))\n}\n",
    );
    let output = rodeo()
        .args(["run", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(String::from_utf8_lossy(&output.stdout), "6\n");
}

#[test]
fn brand_writes_binary() {
    let path = write_src(
        "brandme.rodeo",
        "fn main() -> void {\n    print(\"branded\")\n}\n",
    );
    let out = std::env::temp_dir().join("rodeo-e2e").join("brandme");
    let output = rodeo()
        .args(["brand", path.to_str().unwrap(), "-o", out.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    let run = Command::new(&out).output().unwrap();
    assert_eq!(String::from_utf8_lossy(&run.stdout), "branded\n");
}

#[test]
fn ride_struct_match_and_interp() {
    let path = write_src(
        "repo.rodeo",
        "struct Repo { name: str, stars: i64 }\nfn main() -> !void {\n    let repo: Repo = Repo { name: \"rodeo\", stars: 3 }\n    print(\"{repo.name}:{repo.stars}\")\n    match Ok(value: 1) {\n        Ok(value: i64) => print(str(value)),\n        Err(error: Error) => print(error.msg),\n    }\n}\n",
    );
    let output = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(String::from_utf8_lossy(&output.stdout), "rodeo:3\n1\n");
}

#[test]
fn ride_fs_and_env() {
    let dir = std::env::temp_dir().join("rodeo-e2e-fs");
    fs::create_dir_all(&dir).unwrap();
    let file = dir.join("note.txt");
    let path = write_src(
        "fs.rodeo",
        &format!(
            "fn main() -> !void {{\n    fs.write(\"{}\", \"hi\")?\n    let body: str = fs.read(\"{}\")?\n    print(body)\n    print(env.get_or(\"RODEO_TEST_ENV\", \"missing\"))\n}}\n",
            file.display(),
            file.display()
        ),
    );
    let output = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .env("RODEO_TEST_ENV", "set")
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(String::from_utf8_lossy(&output.stdout), "hi\nset\n");
}

#[test]
fn fs_read_rejects_path_with_interior_nul() {
    let dir = std::env::temp_dir().join("rodeo-e2e-nul");
    fs::create_dir_all(&dir).unwrap();
    let secret = dir.join("secret");
    fs::write(&secret, "classified").unwrap();
    let path_file = dir.join("path.bin");
    let mut raw = secret.display().to_string().into_bytes();
    raw.push(0);
    raw.extend_from_slice(b"ignored");
    fs::write(&path_file, raw).unwrap();
    let src = write_src(
        "nul_path.rodeo",
        &format!(
            "fn main() -> !void {{\n    let raw: str = fs.read(\"{}\")?\n    let body: str = fs.read(raw)?\n    print(body)\n}}\n",
            path_file.display()
        ),
    );
    let output = rodeo()
        .args(["ride", src.to_str().unwrap()])
        .output()
        .unwrap();
    assert_eq!(output.status.code(), Some(1));
    assert!(
        String::from_utf8_lossy(&output.stderr).contains("interior NUL"),
        "{}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert!(!String::from_utf8_lossy(&output.stdout).contains("classified"));
}

#[test]
fn ride_proc_and_time() {
    let path = write_src(
        "proc.rodeo",
        "fn main() -> !void {\n    let out: proc.Output = proc.run([\"echo\", \"hi\"])?\n    print(out.stdout.trim())\n    time.sleep(1ms)\n    print(str(time.duration_ms(5s)))\n}\n",
    );
    let output = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(String::from_utf8_lossy(&output.stdout), "hi\n5000\n");
}

#[test]
fn ride_json_struct() {
    let path = write_src(
        "json.rodeo",
        "struct Repo { name: str, stars: i64 }\nfn main() -> !void {\n    let raw: str = \"\\{\\\"name\\\":\\\"rodeo\\\",\\\"stars\\\":2\\}\"\n    let repo: Repo = json.parse<Repo>(raw)?\n    print(repo.name)\n    print(str(repo.stars))\n    print(json.stringify<Repo>(repo))\n}\n",
    );
    let output = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    let stdout = String::from_utf8_lossy(&output.stdout);
    assert!(stdout.starts_with("rodeo\n2\n"));
    assert!(stdout.contains("\"name\":\"rodeo\""));
}

#[test]
fn ride_task_map() {
    let path = write_src(
        "task.rodeo",
        "fn double(n: i64) -> i64 {\n    return n + n\n}\nfn main() -> !void {\n    let xs: [i64] = task.map([1, 2, 3], double)\n    print(str(xs[0] + xs[1] + xs[2]))\n}\n",
    );
    let output = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(String::from_utf8_lossy(&output.stdout), "12\n");
}

#[test]
fn ride_string_concat_loop_600() {
    let path = write_src(
        "concat600.rodeo",
        "fn main() -> !void {\n    var s: str = \"\"\n    for i: i64 in 0..600 {\n        s = s + \"0123456789\"\n    }\n    print(str(s.len()))\n}\n",
    );
    let output = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(String::from_utf8_lossy(&output.stdout), "6000\n");
}

#[test]
fn ride_list_push_stress() {
    let path = write_src(
        "listpush.rodeo",
        "fn main() -> !void {\n    var xs: [i64] = []\n    for i: i64 in 0..1000000 {\n        xs.push(i)\n    }\n    print(str(xs.len()))\n    print(str(xs[999999]))\n}\n",
    );
    let output = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(String::from_utf8_lossy(&output.stdout), "1000000\n999999\n");
}

#[test]
fn ride_task_arena_growth() {
    let path = write_src(
        "taskarena.rodeo",
        "fn work(x: i64) -> str {\n    var s: str = \"\"\n    for i: i64 in 0..3000 {\n        s = s + \"0123456789\"\n    }\n    return s\n}\nfn main() -> !void {\n    let xs: [i64] = [1, 2, 3, 4, 5, 6, 7, 8]\n    let ys: [str] = task.map(xs, work)\n    var total: i64 = 0\n    for y: str in ys {\n        total = total + y.len()\n    }\n    print(str(total))\n}\n",
    );
    let output = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(String::from_utf8_lossy(&output.stdout), "240000\n");
}

#[test]
fn ride_json_nested_structs_lists_maps() {
    let path = write_src(
        "jsonnest.rodeo",
        "struct Inner { name: str, stars: i64 }\nstruct Outer { login: str, inner: Inner }\nfn main() -> !void {\n    let raw: str = \"\\{\\\"login\\\":\\\"cole\\\",\\\"inner\\\":\\{\\\"name\\\":\\\"rodeo\\\",\\\"stars\\\":7\\}\\}\"\n    let o: Outer = json.parse<Outer>(raw)?\n    print(\"{o.login} {o.inner.name}\")\n    let list_raw: str = \"[\\{\\\"name\\\":\\\"a\\\",\\\"stars\\\":1\\}]\"\n    let xs: [Inner] = json.parse<[Inner]>(list_raw)?\n    print(xs[0].name)\n}\n",
    );
    let output = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(String::from_utf8_lossy(&output.stdout), "cole rodeo\na\n");
}

#[test]
fn ride_error_struct_literal() {
    let path = write_src(
        "errlit.rodeo",
        "fn main() -> !void {\n    let e: Error = Error { msg: \"custom\", code: \"E42\" }\n    print(\"{e.msg} {e.code}\")\n}\n",
    );
    let output = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(String::from_utf8_lossy(&output.stdout), "custom E42\n");
}

#[test]
fn ride_interpolation_call_index_method() {
    let path = write_src(
        "interp.rodeo",
        "fn double(n: i64) -> i64 {\n    return n + n\n}\nfn main() -> !void {\n    let xs: [i64] = [7]\n    let s: str = \"  hi  \"\n    print(\"{xs[0]}\")\n    print(\"[{s.trim()}]\")\n    print(\"{double(3)}\")\n}\n",
    );
    let output = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(String::from_utf8_lossy(&output.stdout), "7\n[hi]\n6\n");
}

#[test]
fn ride_json_map_type_arg() {
    let path = write_src(
        "jsonmap.rodeo",
        "fn main() -> !void {\n    let raw: str = \"\\{\\\"a\\\":1\\}\"\n    let m: {str: i64} = json.parse<{str: i64}>(raw)?\n    print(str(m[\"a\"]))\n    print(json.stringify<{str: i64}>(m))\n}\n",
    );
    let output = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    let stdout = String::from_utf8_lossy(&output.stdout);
    assert!(stdout.starts_with("1\n"), "{stdout}");
    assert!(
        stdout.contains("\"a\":1") || stdout.contains("\"a\": 1"),
        "{stdout}"
    );
}

#[test]
fn ride_match_assign_and_return_arms() {
    let path = write_src(
        "matcharms.rodeo",
        "enum Status { Ready, Failed(msg: str) }\nfn describe(s: Status) -> str {\n    match s {\n        Ready => return \"ready\",\n        Failed(msg: str) => return msg,\n    }\n}\nfn main() -> !void {\n    var out: str = \"\"\n    match Ready {\n        Ready => out = \"ready\",\n        Failed(msg: str) => out = msg,\n    }\n    print(out)\n    print(describe(Ready))\n}\n",
    );
    let output = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(String::from_utf8_lossy(&output.stdout), "ready\nready\n");
}

#[test]
fn ride_mkdir_creates_parents() {
    let dir = std::env::temp_dir()
        .join("rodeo-mkdir-parents")
        .join("a")
        .join("b");
    let _ = fs::remove_dir_all(std::env::temp_dir().join("rodeo-mkdir-parents"));
    let path = write_src(
        "mkdir.rodeo",
        &format!(
            "fn main() -> !void {{\n    fs.mkdir(\"{}\")?\n    print(\"made\")\n}}\n",
            dir.display()
        ),
    );
    let output = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert!(dir.is_dir());
}

#[test]
fn ride_wordcount_usage_exits_nonzero() {
    let root = std::path::PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../..");
    let file = root.join("examples/wordcount.rodeo");
    let output = rodeo()
        .current_dir(&root)
        .args(["ride", file.to_str().unwrap()])
        .output()
        .unwrap();
    assert_eq!(output.status.code(), Some(1));
    let stdout = String::from_utf8_lossy(&output.stdout);
    assert!(stdout.contains("usage: wordcount"));
}

#[test]
fn ride_json_nested_float_and_bool() {
    let path = write_src(
        "jsonfloat.rodeo",
        "struct RepoNoTags { name: str, stars: i64 }\nstruct User { login: str, repo: RepoNoTags, score: f64, active: bool }\nfn main() -> !void {\n    let raw: str = \"\\{\\\"login\\\": \\\"cole\\\", \\\"repo\\\": \\{\\\"name\\\": \\\"rodeo\\\", \\\"stars\\\": 7\\}, \\\"score\\\": 1.5, \\\"active\\\": true\\}\"\n    let b: User = json.parse<User>(raw)?\n    print(b.login)\n    print(b.repo.name)\n    print(str(b.active))\n}\n",
    );
    let output = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(
        String::from_utf8_lossy(&output.stdout),
        "cole\nrodeo\ntrue\n"
    );
}

#[test]
fn ride_interpolation_quoted_arg() {
    let path = write_src(
        "interpquote.rodeo",
        "fn main() -> !void {\n    let s: str = \"rodeo\"\n    print(\"{s.contains(\"ode\")}\")\n}\n",
    );
    let output = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(String::from_utf8_lossy(&output.stdout), "true\n");
}

#[test]
fn ride_task_map_uses_cpu_workers() {
    let path = write_src(
        "taskcpu.rodeo",
        "fn work(i: i64) -> i64 {\n    time.sleep(40ms)\n    return i\n}\nfn main() -> void {\n    var xs: [i64] = []\n    for i: i64 in 0..8 {\n        xs.push(i)\n    }\n    let t0: i64 = time.now_ms()\n    let out: [i64] = task.map(xs, work)\n    let dt: i64 = time.now_ms() - t0\n    print(str(out.len()))\n    print(str(dt < 200))\n}\n",
    );
    let output = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    let stdout = String::from_utf8_lossy(&output.stdout);
    assert!(stdout.starts_with("8\n"), "{stdout}");
}

#[test]
fn ride_task_map_accepts_explicit_workers() {
    let path = write_src(
        "taskworkers.rodeo",
        "fn work(i: i64) -> i64 {\n    return i + 1\n}\nfn main() -> void {\n    let out: [i64] = task.map([1, 2, 3], work, 2)\n    print(\"{out[0]} {out[1]} {out[2]}\")\n}\n",
    );
    let output = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(String::from_utf8_lossy(&output.stdout), "2 3 4\n");
}

#[test]
fn ride_for_in_method_call_evaluates_iterable_once() {
    let path = write_src(
        "forlines.rodeo",
        "fn main() -> !void {\n    var raw: str = \"\"\n    for i: i64 in 0..20000 {\n        raw = raw + \"word \"\n    }\n    var n: i64 = 0\n    for part: str in raw.split(\" \") {\n        if part.len() > 0 {\n            n = n + 1\n        }\n    }\n    print(str(n))\n}\n",
    );
    let start = std::time::Instant::now();
    let output = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(String::from_utf8_lossy(&output.stdout), "20000\n");
    assert!(
        start.elapsed() < std::time::Duration::from_secs(8),
        "for-in split took {:?}",
        start.elapsed()
    );
}

#[test]
fn ride_chained_string_append_1e5() {
    let path = write_src(
        "chainappend.rodeo",
        "fn main() -> !void {\n    var s: str = \"\"\n    for i: i64 in 0..100000 {\n        s = s + \"line-\" + str(i) + \": payload\\n\"\n    }\n    print(str(s.len()))\n}\n",
    );
    let start = std::time::Instant::now();
    let output = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    let stdout = String::from_utf8_lossy(&output.stdout);
    let len: i64 = stdout.trim().parse().unwrap();
    assert!(len > 1_000_000, "unexpected length {len}");
    assert!(
        start.elapsed() < std::time::Duration::from_secs(8),
        "1e5 chained appends took {:?}",
        start.elapsed()
    );
}

#[test]
fn ride_string_append_1e6() {
    let path = write_src(
        "append1e6.rodeo",
        "fn main() -> !void {\n    var s: str = \"\"\n    for i: i64 in 0..1000000 {\n        s = s + \"x\"\n    }\n    print(str(s.len()))\n}\n",
    );
    let start = std::time::Instant::now();
    let output = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(String::from_utf8_lossy(&output.stdout), "1000000\n");
    assert!(
        start.elapsed() < std::time::Duration::from_secs(8),
        "1e6 appends took {:?}",
        start.elapsed()
    );
}

#[test]
fn ride_slice_survives_later_string_growth() {
    let path = write_src(
        "slice_grow.rodeo",
        "fn main() -> !void {\n    var s: str = \"abcd\"\n    let head: str = s.slice(0, 2)\n    for i: i64 in 0..200 {\n        s = s + \"xyz\"\n    }\n    print(head)\n    print(str(s.len()))\n}\n",
    );
    let output = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(String::from_utf8_lossy(&output.stdout), "ab\n604\n");
}

#[test]
fn ride_task_map_preserves_order_under_stress() {
    let path = write_src(
        "taskorder.rodeo",
        "fn id(x: i64) -> i64 {\n    return x\n}\nfn main() -> !void {\n    var xs: [i64] = []\n    for i: i64 in 0..20000 {\n        xs.push(i)\n    }\n    var run: i64 = 0\n    while run < 10 {\n        let ys: [i64] = task.map(xs, id)\n        for i: i64 in 0..20000 {\n            if ys[i] != i {\n                print(\"bad\")\n                return\n            }\n        }\n        run = run + 1\n    }\n    print(\"ok\")\n}\n",
    );
    let output = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(String::from_utf8_lossy(&output.stdout), "ok\n");
}

#[test]
fn ride_reports_type_error() {
    let path = write_src(
        "bad.rodeo",
        "fn main() -> void {\n    let n: i64 = true\n}\n",
    );
    let output = rodeo()
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert_eq!(output.status.code(), Some(1));
    let stderr = String::from_utf8_lossy(&output.stderr);
    assert!(stderr.contains("fix:"));
}

#[test]
fn match_statement_assigns_and_controls_loop_from_blocks() {
    let path = write_src("match-statement.rodeo", "fn main() -> void {\n    var result: i64 = 0\n    match true { true => result = 1, false => result = 2 }\n    print(str(result))\n    for i: i64 in 0..5 {\n        match i == 1 { true => { continue }, false => {} }\n        match i == 3 { true => { break }, false => print(str(i)) }\n    }\n}\n");
    let output = rodeo().arg("ride").arg(&path).output().unwrap();
    assert!(
        output.status.success(),
        "{}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(String::from_utf8_lossy(&output.stdout), "1\n0\n2\n");
}

#[test]
fn i64_parse_preserves_boundaries_and_long_input() {
    let src = r#"
fn main() -> !void {
    print(str(i64.parse("9223372036854775807")?))
    print(str(i64.parse("-9223372036854775808")?))
    print(str(i64.parse(" +12")?))
    print(str("00000000000000000000000000000000000000000000000000000000000000000000000042".to_i64()?))
    for text: str in ["", "1x", "1 ", "9223372036854775808", "-9223372036854775809", "00000000000000000000000000000000000000000000000000000000000000000000000042x"] {
        match i64.parse(text) {
            Ok(value: i64) => print("unexpected {value}"),
            Err(error: Error) => print(error.msg),
        }
    }
}
"#;
    let path = write_src("i64-parse.rodeo", src);
    let output = rodeo().arg("ride").arg(&path).output().unwrap();
    assert!(
        output.status.success(),
        "{}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(String::from_utf8_lossy(&output.stdout), "9223372036854775807\n-9223372036854775808\n12\n42\ninvalid i64\ninvalid i64\ninvalid i64\ninvalid i64\ninvalid i64\ninvalid i64\n");
}
