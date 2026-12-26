use serde::Deserialize;
use std::{
    collections::HashMap,
    env, fs,
    io::{BufRead, BufReader, Read, Write},
    net::TcpStream,
    path::Path,
    process::Command,
    thread,
};
#[derive(Deserialize)]
struct Record {
    id: i64,
    amount: i64,
    category: String,
}
fn walk(path: &Path) -> (i64, u64) {
    let mut count = 0;
    let mut bytes = 0;
    for entry in fs::read_dir(path).unwrap() {
        let entry = entry.unwrap();
        let ty = entry.file_type().unwrap();
        if ty.is_dir() {
            let (n, b) = walk(&entry.path());
            count += n;
            bytes += b;
        } else if ty.is_file() {
            count += 1;
            bytes += entry.metadata().unwrap().len();
        }
    }
    (count, bytes)
}
fn primes(n: i64) -> i64 {
    let mut count = 0;
    for k in 2..n {
        let mut d = 2;
        let mut prime = true;
        while d * d <= k {
            if k % d == 0 {
                prime = false;
                break;
            }
            d += 1;
        }
        if prime {
            count += 1;
        }
    }
    count
}
fn http_group(addr: &str, worker: i64) -> i64 {
    let mut connection = BufReader::new(TcpStream::connect(addr).unwrap());
    connection.get_mut().set_nodelay(true).unwrap();
    let mut sum = 0;
    for i in (worker..500).step_by(8) {
        write!(
            connection.get_mut(),
            "GET /{} HTTP/1.1\r\nHost: {}\r\nConnection: keep-alive\r\n\r\n",
            i,
            addr
        )
        .unwrap();
        connection.get_mut().flush().unwrap();
        let mut status = String::new();
        connection.read_line(&mut status).unwrap();
        assert!(status.contains("200 OK"));
        let mut len = None;
        loop {
            let mut line = String::new();
            connection.read_line(&mut line).unwrap();
            assert!(!line.is_empty());
            if line == "\r\n" {
                break;
            }
            if let Some((key, value)) = line.split_once(':') {
                if key.eq_ignore_ascii_case("content-length") {
                    len = Some(value.trim().parse::<usize>().unwrap());
                }
            }
        }
        let mut body = vec![0; len.unwrap()];
        connection.read_exact(&mut body).unwrap();
        sum += std::str::from_utf8(&body).unwrap().parse::<i64>().unwrap();
    }
    sum
}
fn main() {
    let args: Vec<String> = env::args().collect();
    match args[1].as_str() {
        "json_small" | "json_large" => {
            let data = fs::read(&args[2]).unwrap();
            let rows: Vec<Record> = serde_json::from_slice(&data).unwrap();
            let sum: i64 = rows
                .iter()
                .map(|r| r.id + r.amount + r.category.len() as i64)
                .sum();
            println!("{} {}", rows.len(), sum);
        }
        "csv" => {
            let data = fs::read_to_string(&args[2]).unwrap();
            let (mut count, mut sum) = (0, 0i64);
            for line in data.lines().filter(|l| !l.is_empty()) {
                let mut f = line.split(',');
                sum += f.next().unwrap().parse::<i64>().unwrap()
                    + f.next().unwrap().parse::<i64>().unwrap()
                    + f.next().unwrap().len() as i64;
                count += 1;
            }
            println!("{} {}", count, sum);
        }
        "wordfreq" => {
            let data = fs::read_to_string(&args[2]).unwrap();
            let mut counts = HashMap::new();
            for word in data.split_ascii_whitespace() {
                *counts.entry(word).or_insert(0i64) += 1;
            }
            let mut ordered: Vec<_> = counts.into_iter().collect();
            ordered.sort_unstable_by(|a, b| b.1.cmp(&a.1).then(a.0.cmp(b.0)));
            for (word, c) in ordered.into_iter().take(20) {
                println!("{} {}", word, c);
            }
        }
        "dirwalk" => {
            let (n, b) = walk(Path::new(&args[2]));
            println!("{} {}", n, b);
        }
        "strbuild" => {
            let mut s = String::new();
            for i in 0..500000 {
                use std::fmt::Write;
                writeln!(s, "line-{}-abcdefghijklmnopqrstuvwxyz0123456789", i).unwrap();
            }
            println!("{} {} {}", s.len(), &s[..6], &s[s.len() - 5..s.len() - 1]);
        }
        "mapheavy" => {
            let mut values = HashMap::new();
            for i in 0..1000000i64 {
                values.insert(format!("key-{}", i), i * 3 + 1);
            }
            let sum: i64 = (0..1000000).map(|i| values[&format!("key-{}", i)]).sum();
            println!("{} {}", values.len(), sum);
        }
        "subproc" => {
            let mut sum = 0;
            for i in 0..200 {
                let out = Command::new("/bin/echo")
                    .arg(i.to_string())
                    .output()
                    .unwrap();
                assert!(out.status.success());
                sum += std::str::from_utf8(&out.stdout)
                    .unwrap()
                    .trim()
                    .parse::<i64>()
                    .unwrap();
            }
            println!("{}", sum);
        }
        "http" => {
            let addr = args[2].strip_prefix("http://").unwrap();
            let sum: i64 = thread::scope(|s| {
                (0..8)
                    .map(|i| s.spawn(move || http_group(addr, i)))
                    .collect::<Vec<_>>()
                    .into_iter()
                    .map(|h| h.join().unwrap())
                    .sum()
            });
            println!("{}", sum);
        }
        "cpu_conc" => {
            let sum: i64 = (0..8)
                .map(|i| thread::spawn(move || primes(150000 + i * 1000)))
                .collect::<Vec<_>>()
                .into_iter()
                .map(|h| h.join().unwrap())
                .sum();
            println!("{}", sum);
        }
        _ => panic!("unknown workload"),
    }
}
