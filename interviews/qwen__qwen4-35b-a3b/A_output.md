// ===== 1 =====
struct Repo { name: str, stars: i64 }

fn main() -> !void {
    let url: str = "https://api.github.com/users/colesmcintosh/repos"
    let res: http.Response = http.get(url)?
    let repos: [Repo] = json.parse<[Repo]>(res.body)?
    for repo: Repo in repos where repo.stars > 10 {
        print("{repo.name}: {repo.stars}")
    }
}

// ===== 2 =====
fn main() -> !void {
    let text: str = fs.read("sales.csv")?
    var rows: i64 = 0
    var total: i64 = 0
    for line: str in text.split("\n") where line != "" {
        let cols: [str] = line.split(",")
        if cols[0] != "name" {                 // skip the header row
            rows = rows + 1
            total = total + cols[1].parse<i64>()?
        }
    }
    let summary: str = "rows: {rows}\ntotal: {total}\n"
    fs.write("summary.txt", summary)?
    print(summary)
}

// ===== 3 =====
struct Commit { hash: str, message: str }

fn parse_commit(line: str) -> !Commit {
    let parts: [str] = line.splitn(" ", 2)     // ["abc1234", "the message"]
    if parts.len() < 2 { return Error("malformed line: {line}") }
    return Commit { hash: parts[0], message: parts[1] }
}

fn main() -> !void {
    let out: proc.Output = proc.run("git log --oneline -n 5")?
    if out.code != 0 { return Error("git exited with {out.code}") }
    for line: str in out.stdout.split("\n") where line != "" {
        let c: Commit = parse_commit(line)?
        print("{c.message}")
    }
}

// ===== 4 =====
fn fetch_status(url: str) -> !str {
    let res: http.Response = http.get(url, 5000)?   // 5000 ms timeout
    return "{url} -> {res.status}"
}

fn main() -> !void {
    let urls: [str] = env.args()
    let results: [!str] = task.map(urls, fetch_status)   // one task per url, run concurrently
    for r: !str in results {
        match r {
            Ok(line: str) => print(line),
            Error(msg: str) => print(msg),
        }
    }
}

// ===== 5 =====
fn fetch(url: str, attempt: i64, delay_ms: i64) -> !http.Response {
    let res: !http.Response = http.get(url)
    match res {
        Ok(resp: http.Response) => return resp,
        Error(msg: str) => {
            if attempt >= 5 { return Error(msg) }
            print("attempt {attempt} failed: {msg} -- retrying in {delay_ms}ms")
            time.sleep(delay_ms)
            return fetch(url, attempt + 1, delay_ms * 2)   // 1s, 2s, 4s, 8s
        },
    }
}

fn main() -> !void {
    let url: str = env.args()[0]
    let res: http.Response = fetch(url, 1, 1000)?
    print("fetched {url} ({res.status})")
}

// ===== 6 =====
fn ext_of(path: str) -> str {
    let parts: [str] = path.split(".")
    if parts.len() < 2 { return "" }
    return parts[parts.len() - 1]
}

fn main() -> !void {
    let entries: [fs.Entry] = fs.walk(".")?    // recursive walk of the tree
    let totals: {str: i64} = {}
    for e: fs.Entry in entries where !e.is_dir {
        let ext: str = ext_of(e.path)
        totals[ext] = totals.get(ext, 0) + e.size
    }
    for ext: str in totals.keys() {
        print("{ext}: {totals[ext]}")
    }
}