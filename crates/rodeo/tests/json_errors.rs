use std::fs;
use std::process::Command;

fn ride(name: &str, src: &str) -> std::process::Output {
    let dir = std::env::temp_dir().join("rodeo-json-errors");
    fs::create_dir_all(&dir).unwrap();
    let path = dir.join(name);
    fs::write(&path, src).unwrap();
    Command::new(env!("CARGO_BIN_EXE_rodeo"))
        .env("RODEO_CACHE", {
            let cache = std::env::temp_dir().join("rodeo-json-errors-cache");
            fs::create_dir_all(&cache).unwrap();
            #[cfg(unix)]
            {
                use std::os::unix::fs::PermissionsExt;
                fs::set_permissions(&cache, fs::Permissions::from_mode(0o700)).unwrap();
            }
            cache
        })
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap()
}

#[test]
fn null_declared_field_names_path_and_kind() {
    let output = ride(
        "null_language.rodeo",
        "struct Repo { name: str, language: str }\nfn main() -> !void {\n    let raw: str = \"[\\{\\\"name\\\":\\\"a\\\",\\\"language\\\":\\\"Go\\\"\\},\\{\\\"name\\\":\\\"b\\\",\\\"language\\\":\\\"C\\\"\\},\\{\\\"name\\\":\\\"c\\\",\\\"language\\\":\\\"Rust\\\"\\},\\{\\\"name\\\":\\\"d\\\",\\\"language\\\":null\\}]\"\n    let repos: [Repo] = json.parse<[Repo]>(raw)?\n    print(repos[0].name)\n}\n",
    );
    assert!(!output.status.success());
    let err = String::from_utf8_lossy(&output.stderr);
    assert!(
        err.contains("json: field [3].language: expected str, got null"),
        "{err}"
    );
    assert!(err.contains("fix:"), "{err}");
}

#[test]
fn type_mismatch_names_path_and_kind() {
    let output = ride(
        "type_mismatch.rodeo",
        "struct Repo { name: str, stars: i64 }\nfn main() -> !void {\n    let raw: str = \"\\{\\\"name\\\":\\\"rodeo\\\",\\\"stars\\\":\\\"many\\\"\\}\"\n    let repo: Repo = json.parse<Repo>(raw)?\n    print(repo.name)\n}\n",
    );
    assert!(!output.status.success());
    let err = String::from_utf8_lossy(&output.stderr);
    assert!(
        err.contains("json: field stars: expected i64, got str"),
        "{err}"
    );
    assert!(err.contains("fix:"), "{err}");
}

#[test]
fn missing_field_names_path() {
    let output = ride(
        "missing.rodeo",
        "struct Repo { name: str, stars: i64 }\nfn main() -> !void {\n    let raw: str = \"\\{\\\"name\\\":\\\"rodeo\\\"\\}\"\n    let repo: Repo = json.parse<Repo>(raw)?\n    print(repo.name)\n}\n",
    );
    assert!(!output.status.success());
    let err = String::from_utf8_lossy(&output.stderr);
    assert!(err.contains("json: field stars: missing"), "{err}");
    assert!(err.contains("fix:"), "{err}");
}

fn nested_arrays(depth: usize) -> String {
    let mut raw = String::from("[");
    raw.push_str(&"[".repeat(depth.saturating_sub(1)));
    raw.push('1');
    raw.push_str(&"]".repeat(depth));
    raw
}

fn nested_objects(depth: usize) -> String {
    let mut raw = String::new();
    for _ in 0..depth {
        raw.push_str("{\"a\":");
    }
    raw.push('1');
    for _ in 0..depth {
        raw.push('}');
    }
    raw
}

fn ride_parse_extra(name: &str, json: &str) -> std::process::Output {
    let dir = std::env::temp_dir().join("rodeo-json-errors");
    fs::create_dir_all(&dir).unwrap();
    let json_path = dir.join(format!("{name}.json"));
    fs::write(&json_path, json).unwrap();
    let src = format!(
        "struct Rec {{ n: i64 }}\nfn main() -> !void {{\n    let raw: str = fs.read(\"{}\")?\n    match json.parse<Rec>(raw) {{\n        Ok(rec: Rec) => print(str(rec.n)),\n        Err(error: Error) => print(error.msg),\n    }}\n}}\n",
        json_path.display()
    );
    ride(name, &src)
}

#[test]
fn modest_extra_nesting_is_still_ignored() {
    let json = format!("{{\"n\":1,\"x\":{}}}", nested_arrays(8));
    let output = ride_parse_extra("modest_extra.rodeo", &json);
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    let stdout = String::from_utf8_lossy(&output.stdout);
    assert_eq!(stdout.trim(), "1", "{stdout}");
}

#[test]
fn extra_arrays_at_depth_limit_are_ignored() {
    let json = format!("{{\"n\":1,\"x\":{}}}", nested_arrays(256));
    let output = ride_parse_extra("limit_extra.rodeo", &json);
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    let stdout = String::from_utf8_lossy(&output.stdout);
    assert_eq!(stdout.trim(), "1", "{stdout}");
}

#[test]
fn deep_extra_arrays_are_a_json_error() {
    let json = format!("{{\"n\":1,\"x\":{}}}", nested_arrays(100_000));
    let output = ride_parse_extra("deep_extra_arrays.rodeo", &json);
    assert!(
        output.status.code().is_some(),
        "parser crashed: {:?}",
        output.status
    );
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    let stdout = String::from_utf8_lossy(&output.stdout);
    assert!(stdout.contains("json: nesting is too deep"), "{stdout}");
    assert!(stdout.contains("fix:"), "{stdout}");
}

#[test]
fn deep_extra_objects_are_a_json_error() {
    let json = format!("{{\"n\":1,\"x\":{}}}", nested_objects(100_000));
    let output = ride_parse_extra("deep_extra_objects.rodeo", &json);
    assert!(
        output.status.code().is_some(),
        "parser crashed: {:?}",
        output.status
    );
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    let stdout = String::from_utf8_lossy(&output.stdout);
    assert!(stdout.contains("json: nesting is too deep"), "{stdout}");
    assert!(stdout.contains("fix:"), "{stdout}");
}

#[test]
fn extra_arrays_over_depth_limit_are_a_json_error() {
    let json = format!("{{\"n\":1,\"x\":{}}}", nested_arrays(257));
    let output = ride_parse_extra("over_limit_extra.rodeo", &json);
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    let stdout = String::from_utf8_lossy(&output.stdout);
    assert!(stdout.contains("json: nesting is too deep"), "{stdout}");
}

#[test]
fn deep_json_question_mark_reports_error_without_crashing() {
    let dir = std::env::temp_dir().join("rodeo-json-errors");
    fs::create_dir_all(&dir).unwrap();
    let json_path = dir.join("deep_question.json");
    let json = format!("{{\"n\":1,\"x\":{}}}", nested_arrays(100_000));
    fs::write(&json_path, json).unwrap();
    let src = format!(
        "struct Rec {{ n: i64 }}\nfn main() -> !void {{\n    let raw: str = fs.read(\"{}\")?\n    let rec: Rec = json.parse<Rec>(raw)?\n    print(str(rec.n))\n}}\n",
        json_path.display()
    );
    let output = ride("deep_question.rodeo", &src);
    assert!(
        output.status.code().is_some(),
        "parser crashed: {:?}",
        output.status
    );
    assert!(!output.status.success());
    let err = String::from_utf8_lossy(&output.stderr);
    assert!(err.contains("json: nesting is too deep"), "{err}");
    assert!(err.contains("fix:"), "{err}");
}
