use std::io::{Read, Write};
use std::net::TcpListener;
use std::process::Command;
use std::sync::mpsc;
use std::thread;
use std::time::Duration;

fn start_server() -> (u16, mpsc::Sender<()>) {
    let listener = TcpListener::bind("127.0.0.1:0").unwrap();
    let port = listener.local_addr().unwrap().port();
    let (tx, rx) = mpsc::channel();
    thread::spawn(move || {
        listener.set_nonblocking(true).unwrap();
        loop {
            if rx.try_recv().is_ok() {
                break;
            }
            match listener.accept() {
                Ok((mut stream, _)) => {
                    // Accepted sockets can inherit nonblocking mode. A partial
                    // read would miss `/boom` and fall through to 200.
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
                    let (status, body) = if req.contains("GET /missing") {
                        ("404 Not Found", "missing")
                    } else if req.contains("GET /boom") {
                        ("500 Internal Server Error", "boom")
                    } else {
                        ("200 OK", "ok")
                    };
                    let resp = format!(
                        "HTTP/1.1 {status}\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{body}",
                        body.len()
                    );
                    let _ = stream.write_all(resp.as_bytes());
                }
                Err(_) => thread::sleep(Duration::from_millis(10)),
            }
        }
    });
    (port, tx)
}

#[test]
fn http_status_200_404_500() {
    let (port, stop) = start_server();
    let dir = std::env::temp_dir().join("rodeo-http");
    std::fs::create_dir_all(&dir).unwrap();
    let path = dir.join("status.rodeo");
    std::fs::write(
        &path,
        format!(
            "fn main() -> !void {{\n    let a: http.Response = http.get(\"http://127.0.0.1:{port}/ok\")?\n    let b: http.Response = http.get(\"http://127.0.0.1:{port}/missing\")?\n    let c: http.Response = http.get(\"http://127.0.0.1:{port}/boom\")?\n    print(str(a.status))\n    print(str(a.ok))\n    print(str(b.status))\n    print(str(b.ok))\n    print(str(c.status))\n    print(str(c.ok))\n}}\n"
        ),
    )
    .unwrap();
    let output = Command::new(env!("CARGO_BIN_EXE_rodeo"))
        .args(["ride", path.to_str().unwrap()])
        .output()
        .unwrap();
    let _ = stop.send(());
    assert!(
        output.status.success(),
        "stderr: {}",
        String::from_utf8_lossy(&output.stderr)
    );
    assert_eq!(
        String::from_utf8_lossy(&output.stdout),
        "200\ntrue\n404\nfalse\n500\nfalse\n"
    );
}
