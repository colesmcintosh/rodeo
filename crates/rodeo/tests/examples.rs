use std::fs;
use std::path::PathBuf;
use std::process::Command;

fn repo_root() -> PathBuf {
    PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../..")
}

fn ride(example: &str, args: &[&str]) -> String {
    let root = repo_root();
    let file = root.join("examples").join(example);
    let mut cmd = Command::new(env!("CARGO_BIN_EXE_rodeo"));
    cmd.current_dir(&root).arg("ride").arg(&file);
    if !args.is_empty() {
        cmd.arg("--");
        cmd.args(args);
    }
    let output = cmd.output().unwrap();
    assert!(
        output.status.success(),
        "{} failed: {}",
        example,
        String::from_utf8_lossy(&output.stderr)
    );
    String::from_utf8_lossy(&output.stdout).into_owned()
}

fn golden(name: &str) -> String {
    fs::read_to_string(repo_root().join("examples").join(name)).unwrap()
}

#[test]
fn example_hello() {
    assert_eq!(ride("hello.rodeo", &[]), golden("hello.out"));
}

#[test]
fn example_wordcount() {
    let path = repo_root().join("examples/wordcount.txt");
    assert_eq!(
        ride("wordcount.rodeo", &[path.to_str().unwrap()]),
        golden("wordcount.out")
    );
}

#[test]
fn example_json_repo() {
    assert_eq!(ride("json_repo.rodeo", &[]), golden("json_repo.out"));
}

#[test]
fn example_git_head() {
    assert_eq!(ride("git_head.rodeo", &[]), golden("git_head.out"));
}

#[test]
fn examples_typecheck() {
    let root = repo_root();
    for name in [
        "hello.rodeo",
        "wordcount.rodeo",
        "json_repo.rodeo",
        "git_head.rodeo",
    ] {
        let file = root.join("examples").join(name);
        let output = Command::new(env!("CARGO_BIN_EXE_rodeo"))
            .args(["rope", file.to_str().unwrap()])
            .output()
            .unwrap();
        assert!(
            output.status.success(),
            "{name}: {}",
            String::from_utf8_lossy(&output.stderr)
        );
    }
}
