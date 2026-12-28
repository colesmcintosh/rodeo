use std::fs;
use std::io::{Read, Write};
use std::net::TcpListener;
use std::path::{Path, PathBuf};
use std::process::Command;
use std::sync::mpsc;
use std::thread;
use std::time::Duration;

fn repo_root() -> PathBuf {
    PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../..")
}

fn cookbook_dir(name: &str) -> PathBuf {
    repo_root().join("cookbook").join(name)
}

fn rodeo() -> Command {
    let mut cmd = Command::new(env!("CARGO_BIN_EXE_rodeo"));
    cmd.env(
        "RODEO_CACHE",
        std::env::temp_dir().join(format!("rodeo-cookbook-cache-{}", std::process::id())),
    );
    cmd
}

fn ride(recipe: &str, args: &[&str], env: &[(&str, &str)]) -> (i32, String, String) {
    let root = repo_root();
    let file = cookbook_dir(recipe).join("main.rodeo");
    let mut cmd = rodeo();
    cmd.current_dir(&root).arg("ride").arg(&file);
    if !args.is_empty() {
        cmd.arg("--");
        cmd.args(args);
    }
    for (key, value) in env {
        cmd.env(key, value);
    }
    let output = cmd.output().unwrap();
    (
        output.status.code().unwrap_or(1),
        String::from_utf8_lossy(&output.stdout).into_owned(),
        String::from_utf8_lossy(&output.stderr).into_owned(),
    )
}

fn expected(recipe: &str) -> String {
    fs::read_to_string(cookbook_dir(recipe).join("expected.txt")).unwrap()
}

fn assert_rope_json(recipe: &str) {
    let file = cookbook_dir(recipe).join("main.rodeo");
    let output = rodeo()
        .args(["rope", "--json", file.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "{recipe} rope failed: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    let stdout = String::from_utf8_lossy(&output.stdout);
    assert!(
        stdout.contains("\"ok\": true"),
        "{recipe} rope --json: {stdout}"
    );
}

fn assert_wrangle_stable(recipe: &str) {
    let src = cookbook_dir(recipe).join("main.rodeo");
    let before = fs::read_to_string(&src).unwrap();
    let dir = std::env::temp_dir().join(format!(
        "rodeo-cookbook-fmt-{}-{}",
        std::process::id(),
        recipe
    ));
    fs::create_dir_all(&dir).unwrap();
    let dest = dir.join("main.rodeo");
    fs::copy(&src, &dest).unwrap();
    let output = rodeo()
        .args(["wrangle", dest.to_str().unwrap()])
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "{recipe} wrangle failed: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    let after = fs::read_to_string(&dest).unwrap();
    assert_eq!(before, after, "{recipe} formatting is not stable");
}

fn check_recipe_tools(recipe: &str) {
    assert_rope_json(recipe);
    assert_wrangle_stable(recipe);
}

fn start_github_server(body: String) -> (u16, mpsc::Sender<()>) {
    start_http_server(move |path| {
        if path.starts_with("/users/") && path.ends_with("/repos") {
            (200, "OK", body.clone())
        } else {
            (404, "Not Found", "missing".into())
        }
    })
}

fn start_uptime_server() -> (u16, mpsc::Sender<()>) {
    start_http_server(|path| match path {
        "/missing" => (404, "Not Found", "missing".into()),
        "/boom" => (500, "Internal Server Error", "boom".into()),
        "/slow" => {
            thread::sleep(Duration::from_secs(2));
            (200, "OK", "slow".into())
        }
        _ => (200, "OK", "ok".into()),
    })
}

fn start_http_server<F>(handler: F) -> (u16, mpsc::Sender<()>)
where
    F: Fn(&str) -> (u16, &'static str, String) + Send + Sync + 'static,
{
    let listener = TcpListener::bind("127.0.0.1:0").unwrap();
    let port = listener.local_addr().unwrap().port();
    let (tx, rx) = mpsc::channel();
    let handler = std::sync::Arc::new(handler);
    thread::spawn(move || {
        listener.set_nonblocking(true).unwrap();
        loop {
            if rx.try_recv().is_ok() {
                break;
            }
            match listener.accept() {
                Ok((stream, _)) => {
                    let handler = handler.clone();
                    thread::spawn(move || serve_one(stream, handler.as_ref()));
                }
                Err(_) => thread::sleep(Duration::from_millis(10)),
            }
        }
    });
    (port, tx)
}

fn serve_one<F>(mut stream: std::net::TcpStream, handler: &F)
where
    F: Fn(&str) -> (u16, &'static str, String),
{
    stream.set_nonblocking(false).unwrap();
    let _ = stream.set_read_timeout(Some(Duration::from_secs(2)));
    let mut buf = Vec::new();
    let mut tmp = [0u8; 1024];
    loop {
        match stream.read(&mut tmp) {
            Ok(0) => break,
            Ok(n) => {
                buf.extend_from_slice(&tmp[..n]);
                if buf.windows(4).any(|w| w == b"\r\n\r\n") || buf.len() > 8192 {
                    break;
                }
            }
            Err(_) => break,
        }
    }
    let req = String::from_utf8_lossy(&buf);
    let path = req
        .lines()
        .next()
        .and_then(|line| line.split_whitespace().nth(1))
        .unwrap_or("/");
    let (code, reason, body) = handler(path);
    let resp = format!(
        "HTTP/1.1 {code} {reason}\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{body}",
        body.len()
    );
    let _ = stream.write_all(resp.as_bytes());
}

fn normalize_uptime(stdout: &str, base: &str) -> String {
    let mut out = String::new();
    for line in stdout.lines() {
        let line = line.replace(base, "{{BASE}}");
        if line.starts_with("{{BASE}}/") {
            let parts: Vec<&str> = line.split("  ").collect();
            if parts.len() == 4 {
                out.push_str(&format!(
                    "{}  {}  {{{{LATENCY}}}}  {}\n",
                    parts[0], parts[1], parts[3]
                ));
                continue;
            }
        }
        out.push_str(&line);
        out.push('\n');
    }
    out
}

fn make_git_fixture() -> PathBuf {
    let dir = std::env::temp_dir().join(format!("rodeo-cookbook-git-{}", std::process::id()));
    let _ = fs::remove_dir_all(&dir);
    fs::create_dir_all(&dir).unwrap();
    git(&dir, &["init", "-b", "main"]);
    git(&dir, &["config", "user.email", "cookbook@example.com"]);
    git(&dir, &["config", "user.name", "Cookbook"]);
    commit(&dir, "Alice", "2026-03-01T10:00:00", "a.txt", "one");
    commit(&dir, "Bob", "2026-03-01T11:00:00", "b.txt", "two");
    commit(&dir, "Alice", "2026-03-02T09:00:00", "c.txt", "three");
    commit(&dir, "Alice", "2026-03-02T10:00:00", "d.txt", "four");
    commit(&dir, "Cara", "2026-03-02T12:00:00", "e.txt", "five");
    dir
}

fn git(dir: &Path, args: &[&str]) {
    let output = Command::new("git")
        .current_dir(dir)
        .args(args)
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "git {args:?} failed: {}",
        String::from_utf8_lossy(&output.stderr)
    );
}

fn commit(dir: &Path, author: &str, date: &str, file: &str, msg: &str) {
    fs::write(dir.join(file), format!("{msg}\n")).unwrap();
    git(dir, &["add", file]);
    let output = Command::new("git")
        .current_dir(dir)
        .args(["commit", "-m", msg])
        .env("GIT_AUTHOR_NAME", author)
        .env("GIT_AUTHOR_EMAIL", format!("{author}@example.com"))
        .env("GIT_AUTHOR_DATE", date)
        .env("GIT_COMMITTER_NAME", author)
        .env("GIT_COMMITTER_EMAIL", format!("{author}@example.com"))
        .env("GIT_COMMITTER_DATE", date)
        .output()
        .unwrap();
    assert!(
        output.status.success(),
        "git commit failed: {}",
        String::from_utf8_lossy(&output.stderr)
    );
}

#[test]
fn cookbook_github_repos() {
    check_recipe_tools("01-github-repos");
    let body = fs::read_to_string(cookbook_dir("01-github-repos").join("repos.json")).unwrap();
    let (port, stop) = start_github_server(body);
    let base = format!("http://127.0.0.1:{port}");
    let (code, stdout, stderr) = ride("01-github-repos", &[], &[("GITHUB_API_BASE", &base)]);
    let _ = stop.send(());
    assert_eq!(code, 0, "{stderr}");
    assert_eq!(stdout, expected("01-github-repos"));
}

#[test]
fn cookbook_csv_report() {
    check_recipe_tools("02-csv-report");
    let csv = cookbook_dir("02-csv-report").join("sales.csv");
    let report = std::env::temp_dir().join(format!(
        "rodeo-cookbook-sales-report-{}.txt",
        std::process::id()
    ));
    let (code, stdout, stderr) = ride(
        "02-csv-report",
        &[csv.to_str().unwrap(), report.to_str().unwrap()],
        &[],
    );
    assert_eq!(code, 0, "{stderr}");
    assert_eq!(stdout, expected("02-csv-report"));
    let written = fs::read_to_string(&report).unwrap();
    let want =
        fs::read_to_string(cookbook_dir("02-csv-report").join("report.expected.txt")).unwrap();
    assert_eq!(written, want);
}

#[test]
fn cookbook_log_scan() {
    check_recipe_tools("03-log-scan");
    let log = cookbook_dir("03-log-scan").join("app.log");
    let (code, stdout, stderr) = ride("03-log-scan", &[log.to_str().unwrap(), "50"], &[]);
    assert_eq!(code, 0, "{stderr}");
    assert_eq!(stdout, expected("03-log-scan"));

    let (code, stdout, stderr) = ride("03-log-scan", &[log.to_str().unwrap(), "10"], &[]);
    assert_eq!(code, 1, "threshold should fail: {stderr}");
    assert_eq!(stdout, expected("03-log-scan"));
    assert!(stderr.contains("exceeds threshold"), "{stderr}");
}

#[test]
fn cookbook_uptime_check() {
    check_recipe_tools("04-uptime-check");
    let (port, stop) = start_uptime_server();
    let base = format!("http://127.0.0.1:{port}");
    let urls = std::env::temp_dir().join(format!("rodeo-cookbook-urls-{}.txt", std::process::id()));
    fs::write(
        &urls,
        format!("{base}/ok\n{base}/missing\n{base}/boom\n{base}/slow\n"),
    )
    .unwrap();
    let (code, stdout, stderr) = ride("04-uptime-check", &[urls.to_str().unwrap(), "400ms"], &[]);
    let _ = stop.send(());
    assert_eq!(code, 1, "down URLs should fail: {stderr}");
    assert_eq!(
        normalize_uptime(&stdout, &base),
        expected("04-uptime-check")
    );

    // An invalid port fails before connecting, independently of network timing.
    fs::write(&urls, "http://127.0.0.1:invalid/\n").unwrap();
    let (code, stdout, stderr) = ride("04-uptime-check", &[urls.to_str().unwrap()], &[]);
    assert_eq!(code, 1, "{stderr}");
    assert_eq!(
        normalize_uptime(&stdout, "http://127.0.0.1:invalid"),
        "url  status  latency_ms  result\n{{BASE}}/  0  {{LATENCY}}  error\nchecked: 1\ndown: 1\n"
    );
}

#[test]
fn cookbook_dupe_finder() {
    check_recipe_tools("05-dupe-finder");
    let (code, stdout, stderr) = ride("05-dupe-finder", &["cookbook/05-dupe-finder/tree"], &[]);
    assert_eq!(code, 0, "{stderr}");
    assert_eq!(stdout, expected("05-dupe-finder"));
}

#[test]
fn cookbook_git_stats() {
    check_recipe_tools("06-git-stats");
    let repo = make_git_fixture();
    let (code, stdout, stderr) = ride("06-git-stats", &[repo.to_str().unwrap()], &[]);
    assert_eq!(code, 0, "{stderr}");
    assert_eq!(stdout, expected("06-git-stats"));
}
