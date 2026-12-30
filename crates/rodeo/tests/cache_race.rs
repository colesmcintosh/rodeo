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
    #[cfg(unix)]
    {
        use std::os::unix::fs::PermissionsExt;
        fs::set_permissions(&cache, fs::Permissions::from_mode(0o700)).unwrap();
    }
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

#[cfg(unix)]
#[test]
fn default_cache_is_private_and_rejects_symlinks() {
    use std::os::unix::fs::{symlink, PermissionsExt};

    let stamp = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap()
        .as_nanos();
    let dir = std::env::temp_dir().join(format!("rodeo-private-cache-{stamp}"));
    fs::create_dir_all(&dir).unwrap();
    let src = dir.join("hello.rodeo");
    fs::write(&src, "fn main() -> void {\n    print(\"private\")\n}\n").unwrap();
    let home = dir.join("home");
    let run = || {
        Command::new(env!("CARGO_BIN_EXE_rodeo"))
            .env_remove("RODEO_CACHE")
            .env_remove("XDG_CACHE_HOME")
            .env("HOME", &home)
            .args(["ride", src.to_str().unwrap()])
            .output()
            .unwrap()
    };
    let output = run();
    assert!(
        output.status.success(),
        "{}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(String::from_utf8_lossy(&output.stdout), "private\n");
    let cache = home.join(".cache/rodeo");
    let mode = fs::metadata(&cache).unwrap().permissions().mode();
    assert_eq!(mode & 0o077, 0);
    assert!(fs::read_dir(&cache).unwrap().count() > 0);

    // Never use a cache that another local user can modify.
    fs::set_permissions(&cache, fs::Permissions::from_mode(0o777)).unwrap();
    let output = run();
    assert!(!output.status.success());
    assert!(String::from_utf8_lossy(&output.stderr).contains("cache is not private"));
    fs::set_permissions(&cache, fs::Permissions::from_mode(0o700)).unwrap();

    // Do not follow a pre-existing symlink even to a private directory.
    let other = dir.join("other-cache");
    fs::rename(&cache, &other).unwrap();
    symlink(&other, &cache).unwrap();
    let output = run();
    assert!(!output.status.success());
    assert!(String::from_utf8_lossy(&output.stderr).contains("not a symlink"));
    fs::remove_dir_all(&dir).unwrap();
}

#[cfg(unix)]
#[test]
fn rodeocache_override_rejects_world_writable_directory() {
    use std::os::unix::fs::PermissionsExt;

    let stamp = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap()
        .as_nanos();
    let dir = std::env::temp_dir().join(format!("rodeo-override-cache-{stamp}"));
    let cache = dir.join("cache");
    fs::create_dir_all(&cache).unwrap();
    fs::set_permissions(&cache, fs::Permissions::from_mode(0o777)).unwrap();
    let src = dir.join("hello.rodeo");
    fs::write(&src, "fn main() -> void {\n    print(\"private\")\n}\n").unwrap();
    let output = Command::new(env!("CARGO_BIN_EXE_rodeo"))
        .env("RODEO_CACHE", &cache)
        .args(["ride", src.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(!output.status.success());
    assert!(String::from_utf8_lossy(&output.stderr).contains("cache is not private"));
    fs::remove_dir_all(&dir).unwrap();
}
