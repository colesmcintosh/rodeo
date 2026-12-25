use std::fs;
use std::process::Command;

fn ride(name: &str, src: &str) -> std::process::Output {
    let dir = std::env::temp_dir().join("rodeo-json-errors");
    fs::create_dir_all(&dir).unwrap();
    let path = dir.join(name);
    fs::write(&path, src).unwrap();
    Command::new(env!("CARGO_BIN_EXE_rodeo"))
        .env(
            "RODEO_CACHE",
            std::env::temp_dir().join("rodeo-json-errors-cache"),
        )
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
