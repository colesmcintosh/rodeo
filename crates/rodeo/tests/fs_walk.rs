use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;
#[cfg(target_os = "linux")]
use std::process::Stdio;
#[cfg(target_os = "linux")]
use std::time::{Duration, Instant};

fn rodeo() -> Command {
    let mut cmd = Command::new(env!("CARGO_BIN_EXE_rodeo"));
    cmd.env(
        "RODEO_CACHE",
        std::env::temp_dir().join(format!("rodeo-fs-walk-cache-{}", std::process::id())),
    );
    cmd
}

fn unique_dir(name: &str) -> PathBuf {
    let dir = std::env::temp_dir().join(format!(
        "rodeo-fs-walk-{}-{}-{}",
        name,
        std::process::id(),
        std::time::SystemTime::now()
            .duration_since(std::time::UNIX_EPOCH)
            .unwrap()
            .as_nanos()
    ));
    let _ = fs::remove_dir_all(&dir);
    fs::create_dir_all(&dir).unwrap();
    dir
}

fn ride_walk(root: &Path) -> String {
    let src = unique_dir("src").join("walk.rodeo");
    fs::write(
        &src,
        format!(
            "fn main() -> !void {{\n    let entries: [fs.Entry] = fs.walk(\"{}\")?\n    for e: fs.Entry in entries {{\n        print(\"{{e.path}} {{e.is_file}} {{e.is_dir}} {{e.size}}\")\n    }}\n}}\n",
            root.display()
        ),
    )
    .unwrap();
    let output = rodeo()
        .args(["ride", src.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    String::from_utf8_lossy(&output.stdout).into_owned()
}

#[test]
fn walk_lists_sorted_entries_and_does_not_follow_symlink_loops() {
    let dir = unique_dir("tree");
    fs::create_dir_all(dir.join("real")).unwrap();
    fs::write(dir.join("real/f.txt"), "hi\n").unwrap();
    #[cfg(unix)]
    {
        std::os::unix::fs::symlink("real", dir.join("linkdir")).unwrap();
        std::os::unix::fs::symlink("..", dir.join("real/loop")).unwrap();
        std::os::unix::fs::symlink("real", dir.join("start")).unwrap();
    }
    let stdout = ride_walk(&dir);
    let root = dir.display();
    #[cfg(not(unix))]
    let expected = format!(
        "{root} false true {}\n{root}/real false true {}\n{root}/real/f.txt true false 3\n",
        fs::metadata(&dir).unwrap().len(),
        fs::metadata(dir.join("real")).unwrap().len(),
    );
    #[cfg(unix)]
    let expected = {
        let expected = format!(
            "{root} false true {}\n{root}/linkdir false false {}\n{root}/real false true {}\n{root}/real/f.txt true false 3\n{root}/real/loop false false {}\n{root}/start false false {}\n",
            fs::metadata(&dir).unwrap().len(),
            fs::metadata(dir.join("linkdir")).unwrap().len(),
            fs::metadata(dir.join("real")).unwrap().len(),
            fs::metadata(dir.join("real/loop")).unwrap().len(),
            fs::metadata(dir.join("start")).unwrap().len(),
        );
        let followed = ride_walk(&dir.join("start"));
        assert!(
            followed.contains(&format!(
                "{} true false 3\n",
                dir.join("start").join("f.txt").display()
            )),
            "{followed}"
        );
        expected
    };
    assert_eq!(stdout, expected);
}

#[cfg(target_os = "linux")]
#[test]
fn walk_does_not_recurse_symlink_loops_when_dtype_is_unknown() {
    let dir = unique_dir("unknown");
    let tree = dir.join("tree");
    fs::create_dir_all(tree.join("real")).unwrap();
    fs::write(tree.join("real/f.txt"), "hi\n").unwrap();
    std::os::unix::fs::symlink("..", tree.join("real/loop")).unwrap();

    let preload_c = dir.join("force_unknown.c");
    let preload_so = dir.join("force_unknown.so");
    fs::write(
        &preload_c,
        r#"
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
struct dirent *readdir(DIR *d) {
    static struct dirent *(*real_readdir)(DIR *) = 0;
    if (!real_readdir) real_readdir = (struct dirent *(*)(DIR *))dlsym(RTLD_NEXT, "readdir");
    struct dirent *e = real_readdir(d);
    if (e) e->d_type = DT_UNKNOWN;
    return e;
}
"#,
    )
    .unwrap();
    let status = Command::new("cc")
        .args([
            "-shared",
            "-fPIC",
            "-o",
            preload_so.to_str().unwrap(),
            preload_c.to_str().unwrap(),
            "-ldl",
        ])
        .status()
        .unwrap();
    assert!(status.success());

    let src = dir.join("walk.rodeo");
    fs::write(
        &src,
        format!(
            "fn main() -> !void {{\n    let entries: [fs.Entry] = fs.walk(\"{}\")?\n    print(str(entries.len()))\n}}\n",
            tree.display()
        ),
    )
    .unwrap();
    let bin = dir.join("walk.bin");
    let brand = rodeo()
        .args(["brand", src.to_str().unwrap(), "-o", bin.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        brand.status.success(),
        "brand failed: {}",
        String::from_utf8_lossy(&brand.stderr)
    );

    let mut child = Command::new(&bin)
        .env("LD_PRELOAD", &preload_so)
        .stdout(Stdio::piped())
        .stderr(Stdio::piped())
        .spawn()
        .unwrap();
    let start = Instant::now();
    loop {
        if child.try_wait().unwrap().is_some() {
            let output = child.wait_with_output().unwrap();
            assert!(
                output.status.success(),
                "{}",
                String::from_utf8_lossy(&output.stderr)
            );
            assert_eq!(String::from_utf8_lossy(&output.stdout), "4\n");
            return;
        }
        if start.elapsed() > Duration::from_secs(3) {
            let _ = child.kill();
            panic!("fs.walk followed a symlink loop when d_type was unknown");
        }
        std::thread::sleep(Duration::from_millis(20));
    }
}
