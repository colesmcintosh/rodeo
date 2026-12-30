use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;

fn rodeo() -> Command {
    Command::new(env!("CARGO_BIN_EXE_rodeo"))
}

fn repo_root() -> PathBuf {
    PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../..")
}

fn collect_rodeo_sources(dir: &Path, out: &mut Vec<PathBuf>) {
    for entry in fs::read_dir(dir).unwrap() {
        let path = entry.unwrap().path();
        if path.is_dir() {
            let name = path.file_name().and_then(|n| n.to_str()).unwrap_or("");
            if name == "target" || name == ".git" {
                continue;
            }
            collect_rodeo_sources(&path, out);
        } else if path.extension().is_some_and(|ext| ext == "rodeo") {
            out.push(path);
        }
    }
}

fn wrangle(path: &Path) {
    let output = rodeo()
        .args(["wrangle", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "wrangle {}: {}",
        path.display(),
        String::from_utf8_lossy(&output.stderr)
    );
}

fn rope(path: &Path) {
    let output = rodeo()
        .args(["rope", path.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "rope {}: {}{}",
        path.display(),
        String::from_utf8_lossy(&output.stdout),
        String::from_utf8_lossy(&output.stderr)
    );
}

#[test]
fn formatting_repo_sources_twice_is_noop_and_typechecks() {
    let root = repo_root();
    let mut sources = Vec::new();
    collect_rodeo_sources(&root, &mut sources);
    sources.sort();
    assert!(
        !sources.is_empty(),
        "expected example/test .rodeo sources in the repo"
    );

    let dir = std::env::temp_dir().join(format!(
        "rodeo-fmt-corpus-{}-{}",
        std::process::id(),
        std::time::SystemTime::now()
            .duration_since(std::time::UNIX_EPOCH)
            .unwrap()
            .as_nanos()
    ));
    fs::create_dir_all(&dir).unwrap();

    for src in &sources {
        let rel = src.strip_prefix(&root).unwrap();
        let dest = dir.join(rel);
        fs::create_dir_all(dest.parent().unwrap()).unwrap();
        fs::copy(src, &dest).unwrap();

        wrangle(&dest);
        let once = fs::read_to_string(&dest).unwrap();
        wrangle(&dest);
        let twice = fs::read_to_string(&dest).unwrap();
        assert_eq!(
            once,
            twice,
            "second wrangle was not a no-op for {}",
            rel.display()
        );
        rope(&dest);
    }
}
