use std::fs;
use std::path::PathBuf;
use std::process::Command;

fn repo_root() -> PathBuf {
    PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../..")
}

#[test]
fn parse_github_repos_fixture_ignores_extra_and_null_fields() {
    let fixture =
        PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("tests/fixtures/github_repos.json");
    let dir = std::env::temp_dir().join("rodeo-github-fixture");
    fs::create_dir_all(&dir).unwrap();
    let path = dir.join("taste.rodeo");
    fs::write(
        &path,
        format!(
            "struct Repo {{ name: str, stargazers_count: i64 }}\nfn main() -> !void {{\n    let body: str = fs.read(\"{}\")?\n    let repos: [Repo] = json.parse<[Repo]>(body)?\n    for repo: Repo in repos {{\n        print(\"{{repo.name}}: {{repo.stargazers_count}}\")\n    }}\n}}\n",
            fixture.display()
        ),
    )
    .unwrap();
    let output = Command::new(env!("CARGO_BIN_EXE_rodeo"))
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    let stdout = String::from_utf8_lossy(&output.stdout);
    assert!(stdout.contains("adk-python:"), "{stdout}");
}

#[test]
fn readme_taste_sample_matches_github_field_names() {
    let readme = fs::read_to_string(repo_root().join("README.md")).unwrap();
    assert!(readme.contains("stargazers_count"));
    assert!(!readme.contains("repo.stars"));
}
