use std::fs;
use std::path::Path;
use std::process::Command;

#[test]
fn http_write_rejects_overflowing_chunk_size() {
    let root = Path::new(env!("CARGO_MANIFEST_DIR"));
    let now = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .unwrap()
        .as_nanos();
    let dir = std::env::temp_dir().join(format!("rodeo-http-write-{}-{now}", std::process::id()));
    fs::create_dir(&dir).unwrap();
    let harness = dir.join("http_write_test.c");
    fs::write(
        &harness,
        r#"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} HttpBuf;

size_t rd_test_http_write(char *ptr, size_t size, size_t nmemb, void *userdata);

int main(void) {
    HttpBuf buf = {0};
    char chunk[] = "abcd";
    /* 2 * (SIZE_MAX/2 + 2) wraps to 4 on a 64-bit size_t. */
    if (rd_test_http_write(chunk, 2, (SIZE_MAX / 2) + 2, &buf) != 0) {
        fprintf(stderr, "overflowing chunk was accepted\n");
        return 1;
    }
    if (buf.data != NULL || buf.len != 0) {
        fprintf(stderr, "overflowing chunk mutated the buffer\n");
        return 1;
    }
    if (rd_test_http_write(chunk, 1, 4, &buf) != 4 || buf.len != 4 || memcmp(buf.data, "abcd", 4) != 0) {
        fprintf(stderr, "valid chunk was not stored\n");
        return 1;
    }
    free(buf.data);
    return 0;
}
"#,
    )
    .unwrap();
    let bin = dir.join("http_write_test");
    let cc = std::env::var_os("CC").unwrap_or_else(|| "cc".into());
    let status = Command::new(cc)
        .args([
            "-std=c11",
            "-O0",
            "-DRD_WITH_CURL",
            "-DRD_TEST_HTTP_WRITE",
            "-I",
        ])
        .arg(root.join("runtime"))
        .arg(root.join("runtime/rodeo_rt.c"))
        .arg(&harness)
        .arg("-o")
        .arg(&bin)
        .args(["-lcurl", "-pthread"])
        .status()
        .unwrap();
    assert!(status.success(), "failed to compile HTTP write harness");
    let output = Command::new(&bin).output().unwrap();
    let _ = fs::remove_dir_all(&dir);
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
}
