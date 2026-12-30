use std::process::Command;

fn rodeo() -> Command {
    Command::new(env!("CARGO_BIN_EXE_rodeo"))
}

#[test]
fn help_succeeds() {
    let output = rodeo().arg("help").output().unwrap();
    assert!(output.status.success());
    let stdout = String::from_utf8_lossy(&output.stdout);
    assert!(stdout.contains("ride"));
    assert!(stdout.contains("run"));
    assert!(stdout.contains("saddle"));
    assert!(stdout.contains("repl"));
}

#[test]
fn version_succeeds() {
    let output = rodeo().arg("version").output().unwrap();
    assert!(output.status.success());
    let stdout = String::from_utf8_lossy(&output.stdout);
    assert!(stdout.starts_with("rodeo "));
}

#[test]
fn aliases_are_accepted() {
    for cmd in [
        "ride", "run", "brand", "build", "wrangle", "fmt", "rope", "check", "saddle", "repl",
    ] {
        let output = rodeo().args([cmd, "--help"]).output().unwrap();
        assert!(
            output.status.success(),
            "{cmd} --help failed: {}",
            String::from_utf8_lossy(&output.stderr)
        );
    }
}

#[test]
fn corral_stub_succeeds() {
    let output = rodeo().arg("corral").output().unwrap();
    assert!(output.status.success());
    let stdout = String::from_utf8_lossy(&output.stdout);
    assert!(stdout.contains("stub"));
}

#[test]
fn pkg_alias_matches_corral() {
    let output = rodeo().arg("pkg").output().unwrap();
    assert!(output.status.success());
}

#[test]
fn unknown_command_exits_2() {
    let output = rodeo().arg("gallop").output().unwrap();
    assert_eq!(output.status.code(), Some(2));
    let stderr = String::from_utf8_lossy(&output.stderr);
    assert!(stderr.contains("unknown command"));
    assert!(stderr.contains("fix:"));
}

#[test]
fn rope_checks_a_valid_file() {
    let dir = std::env::temp_dir();
    let path = dir.join("rodeo_rope_ok.rodeo");
    std::fs::write(&path, "fn main() -> !void {\n    print(\"hello\")\n}\n").unwrap();
    let output = rodeo()
        .args(["rope", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "{}",
        String::from_utf8_lossy(&output.stderr)
    );
}

#[test]
fn rope_json_reports_fix() {
    let dir = std::env::temp_dir();
    let path = dir.join("rodeo_rope_bad.rodeo");
    std::fs::write(&path, "fn main() -> void {\n    let n: i64 = true\n}\n").unwrap();
    let output = rodeo()
        .args(["check", "--json", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert_eq!(output.status.code(), Some(1));
    let stdout = String::from_utf8_lossy(&output.stdout);
    assert!(stdout.contains("\"ok\": false"));
    assert!(stdout.contains("\"fix\""));
}

#[test]
fn wrangle_formats_file() {
    let dir = std::env::temp_dir();
    let path = dir.join("rodeo_fmt.rodeo");
    std::fs::write(&path, "fn main() -> !void {\nprint(\"hello\")\n}\n").unwrap();
    let output = rodeo()
        .args(["fmt", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "{}",
        String::from_utf8_lossy(&output.stderr)
    );
    let formatted = std::fs::read_to_string(&path).unwrap();
    assert!(formatted.contains("    print(\"hello\")"));
}

#[test]
fn cold_brand_reuses_precompiled_runtime() {
    let stamp = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .unwrap()
        .as_nanos();
    let dir = std::env::temp_dir().join(format!("rodeo-rt-cache-{stamp}"));
    let cache = dir.join("cache");
    std::fs::create_dir_all(&cache).unwrap();
    #[cfg(unix)]
    {
        use std::os::unix::fs::PermissionsExt;
        std::fs::set_permissions(&cache, std::fs::Permissions::from_mode(0o700)).unwrap();
    }
    let src = dir.join("hello.rodeo");
    std::fs::write(&src, "fn main() -> !void {\n    print(\"hello\")\n}\n").unwrap();

    let first = dir.join("hello1");
    let start = std::time::Instant::now();
    let output = rodeo()
        .env("RODEO_CACHE", &cache)
        .args([
            "brand",
            src.to_str().unwrap(),
            "-o",
            first.to_str().unwrap(),
        ])
        .output()
        .unwrap();
    let first_elapsed = start.elapsed();
    assert!(
        output.status.success(),
        "{}",
        String::from_utf8_lossy(&output.stderr)
    );
    let objs: Vec<_> = std::fs::read_dir(&cache)
        .unwrap()
        .filter_map(|e| e.ok())
        .filter(|e| e.file_name().to_string_lossy().starts_with("rt-"))
        .collect();
    assert!(
        !objs.is_empty(),
        "expected a cached runtime object directory"
    );
    assert!(
        first_elapsed < std::time::Duration::from_secs(8),
        "cold brand took {first_elapsed:?}"
    );

    let second_src = dir.join("hello2.rodeo");
    std::fs::write(
        &second_src,
        "fn main() -> !void {\n    print(\"again\")\n}\n",
    )
    .unwrap();
    let second = dir.join("hello2");
    let start = std::time::Instant::now();
    let output = rodeo()
        .env("RODEO_CACHE", &cache)
        .args([
            "brand",
            second_src.to_str().unwrap(),
            "-o",
            second.to_str().unwrap(),
        ])
        .output()
        .unwrap();
    let second_elapsed = start.elapsed();
    assert!(
        output.status.success(),
        "{}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert!(
        second_elapsed < std::time::Duration::from_secs(3),
        "warm-runtime brand took {second_elapsed:?}"
    );
}

#[test]
fn hello_binary_does_not_link_libcurl() {
    let stamp = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .unwrap()
        .as_nanos();
    let dir = std::env::temp_dir().join(format!("rodeo-no-curl-{stamp}"));
    std::fs::create_dir_all(&dir).unwrap();
    let src = dir.join("hello.rodeo");
    let bin = dir.join("hello");
    std::fs::write(&src, "fn main() -> !void {\n    print(\"hello\")\n}\n").unwrap();
    let output = rodeo()
        .env("RODEO_CACHE", {
            let cache = dir.join("cache");
            std::fs::create_dir_all(&cache).unwrap();
            #[cfg(unix)]
            {
                use std::os::unix::fs::PermissionsExt;
                std::fs::set_permissions(&cache, std::fs::Permissions::from_mode(0o700)).unwrap();
            }
            cache
        })
        .args(["brand", src.to_str().unwrap(), "-o", bin.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "{}",
        String::from_utf8_lossy(&output.stderr)
    );
    #[cfg(target_os = "linux")]
    {
        let linked = Command::new("ldd").arg(&bin).output().unwrap();
        let text = String::from_utf8_lossy(&linked.stdout);
        assert!(!text.contains("libcurl"), "{text}");
    }
    #[cfg(target_os = "macos")]
    {
        let linked = Command::new("otool")
            .args(["-L", bin.to_str().unwrap()])
            .output()
            .unwrap();
        let text = String::from_utf8_lossy(&linked.stdout);
        assert!(!text.contains("libcurl"), "{text}");
    }
}

#[test]
fn ride_without_file_names_the_fix() {
    let output = rodeo().arg("ride").output().unwrap();
    assert_eq!(output.status.code(), Some(2));
    let stderr = String::from_utf8_lossy(&output.stderr);
    assert!(stderr.contains("fix:"));
    assert!(stderr.contains("script.rodeo"));
}

#[test]
fn missing_compiler_is_reported_before_missing_http_headers() {
    let dir = std::env::temp_dir().join(format!("rodeo-no-cc-{}", std::process::id()));
    std::fs::create_dir(&dir).unwrap();
    let cache = dir.join("cache");
    let src = dir.join("test.rodeo");
    for statement in [
        r#"print("hello")"#,
        r#"let response: http.Response = http.get("https://example.org")?"#,
    ] {
        std::fs::write(
            &src,
            format!("fn main() -> !void {{\n    {statement}\n}}\n"),
        )
        .unwrap();
        let output = rodeo()
            .env("RODEO_CACHE", &cache)
            .env("CC", dir.join("missing-cc"))
            .arg("ride")
            .arg(&src)
            .output()
            .unwrap();
        let error = String::from_utf8_lossy(&output.stderr);
        assert_eq!(output.status.code(), Some(1));
        assert!(
            error.contains("E0401") && error.contains("set CC"),
            "{error}"
        );
        assert!(!error.contains("libcurl"), "{error}");
        assert_eq!(std::fs::read_dir(&cache).unwrap().count(), 0);
    }
    std::fs::remove_dir_all(dir).unwrap();
}
