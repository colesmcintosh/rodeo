use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;

fn rodeo() -> Command {
    Command::new(env!("CARGO_BIN_EXE_rodeo"))
}

fn repo_root() -> PathBuf {
    PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../..")
}

fn ride_file(path: &Path, args: &[&str], cwd: &Path) -> (i32, String, String) {
    let mut cmd = rodeo();
    cmd.current_dir(cwd).arg("ride").arg(path);
    if !args.is_empty() {
        cmd.arg("--");
        cmd.args(args);
    }
    let output = cmd.output().unwrap();
    (
        output.status.code().unwrap_or(1),
        String::from_utf8_lossy(&output.stdout).into_owned(),
        String::from_utf8_lossy(&output.stderr).into_owned(),
    )
}

fn format_copy(src: &Path) -> PathBuf {
    let dir = std::env::temp_dir().join("rodeo-fmt-roundtrip");
    fs::create_dir_all(&dir).unwrap();
    let dest = dir.join(src.file_name().unwrap());
    fs::copy(src, &dest).unwrap();
    let output = rodeo()
        .args(["wrangle", dest.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "wrangle {}: {}",
        dest.display(),
        String::from_utf8_lossy(&output.stderr)
    );
    dest
}

fn assert_format_preserves(src: &Path, args: &[&str], cwd: &Path) {
    let before = fs::read_to_string(src).unwrap();
    let (code1, out1, err1) = ride_file(src, args, cwd);
    assert_eq!(code1, 0, "{} failed before format: {err1}", src.display());

    let formatted = format_copy(src);
    let after = fs::read_to_string(&formatted).unwrap();
    let again = rodeo::fmt::format_source(formatted.to_str().unwrap(), &after).unwrap();
    assert_eq!(
        after,
        again,
        "format is not idempotent for {}",
        src.display()
    );

    let (code2, out2, err2) = ride_file(&formatted, args, cwd);
    assert_eq!(code2, 0, "{} failed after format: {err2}", src.display());
    assert_eq!(
        out1,
        out2,
        "formatting changed output of {}\nbefore:\n{before}\nafter:\n{after}",
        src.display()
    );
}

#[test]
fn formatting_examples_preserves_output_and_is_idempotent() {
    let root = repo_root();
    assert_format_preserves(&root.join("examples/hello.rodeo"), &[], &root);
    let wordcount = root.join("examples/wordcount.txt");
    assert_format_preserves(
        &root.join("examples/wordcount.rodeo"),
        &[wordcount.to_str().unwrap()],
        &root,
    );
    assert_format_preserves(&root.join("examples/json_repo.rodeo"), &[], &root);
    assert_format_preserves(&root.join("examples/git_head.rodeo"), &[], &root);
}

#[test]
fn formatting_wordcount_keeps_interpolation() {
    let root = repo_root();
    let formatted = format_copy(&root.join("examples/wordcount.rodeo"));
    let text = fs::read_to_string(&formatted).unwrap();
    assert!(text.contains("print(\"lines: {lines}\")"), "{text}");
    assert!(!text.contains("\\{lines\\}"), "{text}");
}
