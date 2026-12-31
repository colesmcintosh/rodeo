use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;

fn compile_harness() -> (PathBuf, PathBuf) {
    let root = Path::new(env!("CARGO_MANIFEST_DIR"));
    let now = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .unwrap()
        .as_nanos();
    let dir = std::env::temp_dir().join(format!("rodeo-proc-run-{}-{now}", std::process::id()));
    fs::create_dir(&dir).unwrap();
    let harness = dir.join("proc_run_test.c");
    fs::write(
        &harness,
        r#"
#include "rodeo_rt.h"
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static const char k_secret[] = "SECRET_FD_PAYLOAD";

static int fail(const char *msg) {
    fprintf(stderr, "%s\n", msg);
    return 1;
}

static RdVal str_arg(const char *s) {
    return rd_str_lit(s, (int64_t)strlen(s));
}

static int run_echo(void) {
    RdVal args = rd_list_new();
    rd_list_push(args, str_arg("/bin/echo"));
    rd_list_push(args, str_arg("ok"));
    RdVal r = rd_proc_run(args);
    if (r.tag != RD_OK) return fail("echo proc.run failed");
    RdVal out = rd_ok_value(r);
    RdVal stdout_s = rd_struct_get(out, "stdout");
    if (stdout_s.as.s.len < 2 || memcmp(stdout_s.as.s.ptr, "ok", 2) != 0) {
        return fail("echo stdout was wrong");
    }
    return 0;
}

static int run_leak(const char *self) {
    char path[64];
    snprintf(path, sizeof path, "/tmp/rodeo-proc-fd-%ld", (long)getpid());
    int fd = open(path, O_RDWR | O_CREAT | O_EXCL, 0600);
    if (fd < 0) return fail("open secret failed");
    if (write(fd, k_secret, sizeof k_secret - 1) != (ssize_t)(sizeof k_secret - 1)) {
        return fail("write secret failed");
    }
    if (lseek(fd, 0, SEEK_SET) < 0) return fail("lseek failed");
    int flags = fcntl(fd, F_GETFD);
    if (flags < 0 || (flags & FD_CLOEXEC)) return fail("parent fd already cloexec");
    /* Prefer a high fd so a tiny close loop cannot hide a Darwin rlimit hole. */
    int probe = fcntl(fd, F_DUPFD, 200);
    if (probe < 0) probe = fd;
    flags = fcntl(probe, F_GETFD);
    if (flags < 0 || (flags & FD_CLOEXEC)) return fail("probe fd already cloexec");
    char num[32];
    int n = snprintf(num, sizeof num, "%d", probe);
    RdVal args = rd_list_new();
    rd_list_push(args, str_arg(self));
    rd_list_push(args, str_arg("--probe"));
    rd_list_push(args, rd_str_lit(num, n));
    RdVal r = rd_proc_run(args);
    unlink(path);
    if (probe != fd) close(probe);
    close(fd);
    if (r.tag != RD_OK) {
        RdVal msg = rd_struct_get(r, "msg");
        fprintf(stderr, "proc.run failed: %.*s\n", (int)msg.as.s.len, msg.as.s.ptr);
        return 1;
    }
    RdVal out = rd_ok_value(r);
    RdVal stdout_s = rd_struct_get(out, "stdout");
    if (stdout_s.as.s.len == 7 && memcmp(stdout_s.as.s.ptr, "closed\n", 7) == 0) return 0;
    fprintf(
        stderr,
        "child inherited fd %d: %.*s\n",
        probe,
        (int)stdout_s.as.s.len,
        stdout_s.as.s.ptr
    );
    return 1;
}

int main(int argc, char **argv) {
    if (argc >= 3 && strcmp(argv[1], "--probe") == 0) {
        int fd = 0;
        for (const char *p = argv[2]; *p; p++) {
            if (*p < '0' || *p > '9') return 2;
            fd = fd * 10 + (*p - '0');
        }
        char buf[32];
        ssize_t got = read(fd, buf, sizeof buf);
        if (got > 0) {
            fwrite(buf, 1, (size_t)got, stdout);
            return 0;
        }
        if (fcntl(fd, F_GETFD) != -1) {
            fputs("leaked\n", stdout);
            return 0;
        }
        fputs("closed\n", stdout);
        return 0;
    }
    rd_init(argc, argv);
    if (argc < 2) return 2;
    if (strcmp(argv[1], "echo") == 0) return run_echo();
    if (strcmp(argv[1], "leak") == 0) return run_leak(argv[0]);
    return 2;
}
"#,
    )
    .unwrap();
    let bin = dir.join("proc_run_test");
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
    assert!(status.success(), "failed to compile proc.run harness");
    (dir, bin)
}

fn run_case(bin: &Path, case: &str) -> std::process::Output {
    Command::new(bin).arg(case).output().unwrap()
}

#[test]
fn proc_run_captures_argument_list_stdout() {
    let (dir, bin) = compile_harness();
    let output = run_case(&bin, "echo");
    let _ = fs::remove_dir_all(&dir);
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
}

#[test]
fn proc_run_does_not_leak_parent_file_descriptors() {
    let (dir, bin) = compile_harness();
    let output = run_case(&bin, "leak");
    let _ = fs::remove_dir_all(&dir);
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert!(!String::from_utf8_lossy(&output.stderr).contains("SECRET_FD_PAYLOAD"));
}
