use std::fs;
use std::path::Path;
use std::process::Command;
use std::sync::atomic::{AtomicU64, Ordering};

static HARNESS_SEQ: AtomicU64 = AtomicU64::new(0);

fn compile_harness() -> (std::path::PathBuf, std::path::PathBuf) {
    let root = Path::new(env!("CARGO_MANIFEST_DIR"));
    let now = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .unwrap()
        .as_nanos();
    let seq = HARNESS_SEQ.fetch_add(1, Ordering::Relaxed);
    let dir = std::env::temp_dir().join(format!(
        "rodeo-str-concat-{}-{now}-{seq}",
        std::process::id()
    ));
    fs::create_dir(&dir).unwrap();
    let harness = dir.join("str_concat_test.c");
    fs::write(
        &harness,
        r#"
#include "rodeo_rt.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static RdVal fake_str(const char *p, int64_t len) {
    RdVal v;
    v.tag = RD_STR;
    v.as.s.ptr = p;
    v.as.s.len = len;
    v.as.s.cap = 0;
    return v;
}

int main(int argc, char **argv) {
    rd_init(argc, argv);
    if (argc < 2) return 2;
    if (strcmp(argv[1], "ok") == 0) {
        RdVal joined = rd_concat(rd_str_lit("ab", 2), rd_str_lit("cd", 2));
        if (joined.tag != RD_STR || joined.as.s.len != 4 || memcmp(joined.as.s.ptr, "abcd", 4) != 0) {
            fprintf(stderr, "concat produced the wrong bytes\n");
            return 1;
        }
        RdVal grown = rd_str_append(rd_str_lit("", 0), rd_str_lit("hello", 5));
        grown = rd_str_append(grown, rd_str_lit(" world", 6));
        if (grown.as.s.len != 11 || memcmp(grown.as.s.ptr, "hello world", 11) != 0) {
            fprintf(stderr, "append produced the wrong bytes\n");
            return 1;
        }
        RdVal parts = rd_list_new();
        RdVal left = rd_str_lit("a", 1);
        RdVal right = rd_str_lit("b", 1);
        rd_list_push(parts, left);
        rd_list_push(parts, right);
        RdVal joined_list = rd_str_join(parts, rd_str_lit(",", 1));
        if (joined_list.as.s.len != 3 || memcmp(joined_list.as.s.ptr, "a,b", 3) != 0) {
            fprintf(stderr, "join produced the wrong bytes\n");
            return 1;
        }
        return 0;
    }
    if (strcmp(argv[1], "concat-overflow") == 0) {
        /* (INT64_MAX - 1) + 2 + 1 wraps the allocation size. */
        rd_concat(fake_str("a", INT64_MAX - 1), fake_str("b", 2));
        fprintf(stderr, "overflowing concat was accepted\n");
        return 1;
    }
    if (strcmp(argv[1], "append-overflow") == 0) {
        rd_str_append(fake_str("a", INT64_MAX), fake_str("b", 1));
        fprintf(stderr, "overflowing append was accepted\n");
        return 1;
    }
    return 2;
}
"#,
    )
    .unwrap();
    let bin = dir.join("str_concat_test");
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
    assert!(status.success(), "failed to compile string concat harness");
    (dir, bin)
}

fn run_case(bin: &Path, case: &str) -> std::process::Output {
    Command::new(bin).arg(case).output().unwrap()
}

#[test]
fn str_concat_and_append_keep_normal_results() {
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
fn str_concat_rejects_overflowing_lengths() {
    let (dir, bin) = compile_harness();
    let output = run_case(&bin, "concat-overflow");
    let _ = fs::remove_dir_all(&dir);
    assert_eq!(output.status.code(), Some(1));
    let err = String::from_utf8_lossy(&output.stderr);
    assert!(err.contains("integer overflow"), "{err}");
    assert!(!err.contains("segmentation fault"), "{err}");
}

#[test]
fn str_append_rejects_overflowing_lengths() {
    let (dir, bin) = compile_harness();
    let output = run_case(&bin, "append-overflow");
    let _ = fs::remove_dir_all(&dir);
    assert_eq!(output.status.code(), Some(1));
    let err = String::from_utf8_lossy(&output.stderr);
    assert!(err.contains("integer overflow"), "{err}");
    assert!(!err.contains("segmentation fault"), "{err}");
}
