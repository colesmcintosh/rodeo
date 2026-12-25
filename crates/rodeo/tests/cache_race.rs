use std::fs;
use std::process::{Command, Stdio};
use std::thread;
use std::time::{SystemTime, UNIX_EPOCH};

#[test]
fn parallel_ride_same_script_cold_cache() {
    let stamp = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap()
        .as_nanos();
    let dir = std::env::temp_dir().join(format!("rodeo-cache-race-{stamp}"));
    let cache = dir.join("cache");
    fs::create_dir_all(&cache).unwrap();
    let src = dir.join("hello.rodeo");
    fs::write(&src, "fn main() -> !void {\n    print(\"cache-ok\")\n}\n").unwrap();

    let mut children = Vec::new();
    for _ in 0..32 {
        let child = Command::new(env!("CARGO_BIN_EXE_rodeo"))
            .env("RODEO_CACHE", &cache)
            .args(["ride", src.to_str().unwrap()])
            .stdout(Stdio::piped())
            .stderr(Stdio::piped())
            .spawn()
            .unwrap();
        children.push(child);
    }

    let handles: Vec<_> = children
        .into_iter()
        .map(|child| thread::spawn(move || child.wait_with_output().unwrap()))
        .collect();

    for handle in handles {
        let output = handle.join().unwrap();
        assert!(
            output.status.success(),
            "stderr: {}",
            String::from_utf8_lossy(&output.stderr)
        );
        assert_eq!(String::from_utf8_lossy(&output.stdout), "cache-ok\n");
    }
}
