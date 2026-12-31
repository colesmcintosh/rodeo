use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;

fn compile_harness() -> (PathBuf, PathBuf) {
    let root = Path::new(env!("CARGO_MANIFEST_DIR"));
    let now = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .unwrap()
        .as_nanos();
    let dir = std::env::temp_dir().join(format!("rodeo-map-lookup-{}-{now}", std::process::id()));
    fs::create_dir(&dir).unwrap();
    let harness = dir.join("map_lookup_test.c");
    fs::write(
        &harness,
        r#"
#include "rodeo_rt.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define STR(s) rd_str_static(s, (int64_t)(sizeof(s) - 1))

static int64_t get_i64(RdVal map, RdVal key) {
    return rd_as_i64(rd_map_get(map, key));
}

static void fail(const char *msg) {
    fprintf(stderr, "%s\n", msg);
    exit(1);
}

static int counts_ok(void) {
    RdVal m = rd_map_new();
    rd_map_update(m, STR(""), rd_i64(0), rd_i64(1), rd_add);
    rd_map_update(m, STR(""), rd_i64(0), rd_i64(1), rd_add);
    rd_map_update(m, STR("café"), rd_i64(0), rd_i64(3), rd_add);
    rd_map_update(m, STR("日本語"), rd_i64(0), rd_i64(1), rd_add);
    rd_map_update(m, STR("日本語"), rd_i64(0), rd_i64(4), rd_add);
    rd_map_update(m, STR("a"), rd_i64(0), rd_i64(1), rd_add);
    rd_map_update(m, STR("ab"), rd_i64(0), rd_i64(1), rd_add);
    rd_map_update(m, STR("abc"), rd_i64(0), rd_i64(1), rd_add);
    if (get_i64(m, STR("")) != 2) fail("empty key count");
    if (get_i64(m, STR("café")) != 3) fail("unicode latin count");
    if (get_i64(m, STR("日本語")) != 5) fail("unicode cjk count");
    if (get_i64(m, STR("a")) != 1 || get_i64(m, STR("ab")) != 1 || get_i64(m, STR("abc")) != 1) {
        fail("prefix keys");
    }
    if (rd_as_i64(rd_map_len(m)) != 6) fail("unique keys");
    /* Stored hashes distinguish similar keys; this field is the lookup cache. */
    if (m.as.map->len < 2) fail("need hashed entries");
    if (m.as.map->data[0].hash == m.as.map->data[1].hash &&
        !(m.as.map->data[0].key_is_str && m.as.map->data[1].key_is_str &&
          m.as.map->data[0].key_s.len == m.as.map->data[1].key_s.len &&
          !memcmp(m.as.map->data[0].key_s.ptr, m.as.map->data[1].key_s.ptr,
                  (size_t)m.as.map->data[0].key_s.len))) {
        fail("distinct keys stored the same hash");
    }
    char buf[16];
    RdVal many = rd_map_new();
    for (int i = 0; i < 256; i++) {
        int n = snprintf(buf, sizeof buf, "word%04d", i);
        RdVal key = rd_str_lit(buf, n);
        rd_map_update(many, key, rd_i64(0), rd_i64(1), rd_add);
        rd_map_update(many, key, rd_i64(0), rd_i64(1), rd_add);
    }
    if (rd_as_i64(rd_map_len(many)) != 256) fail("similar-key unique");
    for (int i = 0; i < 256; i++) {
        int n = snprintf(buf, sizeof buf, "word%04d", i);
        if (get_i64(many, rd_str_lit(buf, n)) != 2) fail("similar-key count");
    }
    RdVal ints = rd_map_new();
    for (int64_t i = 0; i < 64; i++) {
        rd_map_update(ints, rd_i64(i), rd_i64(0), rd_i64(i + 1), rd_add);
    }
    if (get_i64(ints, rd_i64(63)) != 64) fail("i64 key count");
    return 0;
}

int main(int argc, char **argv) {
    rd_init(argc, argv);
    if (argc < 2) return 2;
    if (strcmp(argv[1], "ok") == 0) return counts_ok();
    if (strcmp(argv[1], "overflow") == 0) {
        RdVal m = rd_map_new();
        rd_map_update(m, STR("k"), rd_i64(INT64_MAX), rd_i64(1), rd_add);
        fprintf(stderr, "overflowing map update was accepted\n");
        return 1;
    }
    if (strcmp(argv[1], "overflow-hit") == 0) {
        RdVal m = rd_map_new();
        rd_map_update(m, STR("k"), rd_i64(INT64_MAX - 1), rd_i64(1), rd_add);
        rd_map_update(m, STR("k"), rd_i64(0), rd_i64(1), rd_add);
        fprintf(stderr, "overflowing map increment was accepted\n");
        return 1;
    }
    return 2;
}
"#,
    )
    .unwrap();
    let bin = dir.join("map_lookup_test");
    let cc = std::env::var_os("CC").unwrap_or_else(|| "cc".into());
    let status = Command::new(cc)
        .args(["-std=c11", "-O0", "-I"])
        .arg(root.join("runtime"))
        .arg(root.join("runtime/rodeo_rt.c"))
        .arg(&harness)
        .arg("-o")
        .arg(&bin)
        .arg("-pthread")
        .status()
        .unwrap();
    assert!(status.success(), "failed to compile map lookup harness");
    (dir, bin)
}

fn run_case(bin: &Path, case: &str) -> std::process::Output {
    Command::new(bin).arg(case).output().unwrap()
}

fn ride(name: &str, src: &str) -> std::process::Output {
    let dir = std::env::temp_dir().join("rodeo-map-lookup-ride");
    fs::create_dir_all(&dir).unwrap();
    let path = dir.join(name);
    fs::write(&path, src).unwrap();
    Command::new(env!("CARGO_BIN_EXE_rodeo"))
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap()
}

fn stdout_ok(output: &std::process::Output) -> String {
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    String::from_utf8_lossy(&output.stdout).into_owned()
}

#[test]
fn map_update_counts_empty_unicode_and_colliding_keys() {
    let (dir, bin) = compile_harness();
    let output = run_case(&bin, "ok");
    let _ = fs::remove_dir_all(&dir);
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
}

#[test]
fn map_update_rejects_overflow_on_insert_and_hit() {
    let (dir, bin) = compile_harness();
    for case in ["overflow", "overflow-hit"] {
        let output = run_case(&bin, case);
        assert_eq!(output.status.code(), Some(1), "{case}");
        let err = String::from_utf8_lossy(&output.stderr);
        assert!(err.contains("integer overflow"), "{case}: {err}");
        assert!(!err.contains("segmentation fault"), "{case}: {err}");
    }
    let _ = fs::remove_dir_all(&dir);
}

#[test]
fn ride_word_counts_keep_empty_unicode_and_similar_keys() {
    let output = ride(
        "map_lookup.rodeo",
        r#"
fn main() -> !void {
    let counts: {str: i64} = {}
    let body: str = "  café café 日本語\nword0000 word0001 word0000\n"
    for line: str in body.lines() {
        for word: str in line.split(" ") {
            counts.set(word, counts.get_or(word, 0) + 1)
        }
    }
    let empty: str = ""
    let cafe: str = "café"
    let cjk: str = "日本語"
    print("{counts[empty]} {counts[cafe]} {counts[cjk]} {counts["word0000"]} {counts["word0001"]} {counts.len()}")
}
"#,
    );
    assert_eq!(stdout_ok(&output), "2 2 1 2 1 5\n");
}
