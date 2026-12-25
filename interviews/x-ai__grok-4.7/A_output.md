// ===== 1 =====
// GitHub's star count field is stargazers_count
struct Repo { name: str, stargazers_count: i64 }

fn main() -> !void {
    let res: http.Response = http.get("https://api.github.com/users/colesmcintosh/repos")?
    let repos: [Repo] = json.parse<[Repo]>(res.body)?
    for repo: Repo in repos where repo.stargazers_count > 10 {
        print(repo.name)
    }
}

// ===== 2 =====
fn main() -> !void {
    let text: str = fs.read("sales.csv")?
    var count: i64 = 0
    var total: f64 = 0.0
    var header: bool = true
    for line: str in str.lines(text) {
        let trimmed: str = str.trim(line)
        if trimmed != "" {
            if header {
                header = false
            } else {
                let cols: [str] = str.split(trimmed, ",")
                if len(cols) >= 2 {
                    let amount: f64 = f64.parse(str.trim(cols[1]))?
                    total = total + amount
                    count = count + 1
                }
            }
        }
    }
    let summary: str = "row_count: {count}\ntotal_amount: {total}\n"
    fs.write("summary.txt", summary)?
}

// ===== 3 =====
struct Commit { hash: str, message: str }

fn main() -> !void {
    let output: str = proc.run("git log --oneline -n 5")?
    var commits: [Commit] = []
    for line: str in str.lines(output) where str.trim(line) != "" {
        let trimmed: str = str.trim(line)
        let parts: [str] = str.split_once(trimmed, " ")
        let hash: str = parts[0]
        let message: str = parts[1]
        commits = append(commits, Commit { hash: hash, message: message })
    }
    for commit: Commit in commits {
        print(commit.message)
    }
}

// ===== 4 =====
struct Fetch { url: str, status: i64 }

fn fetch(url: str) -> !Fetch {
    let timeout_s: i64 = 5
    let res: http.Response = http.get_timeout(url, timeout_s)?
    return Fetch { url: url, status: res.status }
}

fn main() -> !void {
    let urls: [str] = env.args()
    let results: [Fetch] = task.parallel(urls, fetch)?
    for item: Fetch in results {
        print("{item.url}: {item.status}")
    }
}

// ===== 5 =====
// match on a !T call catches the error; ? would propagate and could not retry
// one attempt, then up to 5 retries; backoff sleeps 1s, 2s, 4s, 8s, 16s
fn fetch_retry(url: str) -> !http.Response {
    var delay_s: i64 = 1
    for attempt: i64 in [1, 2, 3, 4, 5] {
        match http.get(url) {
            Ok(res: http.Response) => return res,
            Err(msg: str) => {
                print("attempt {attempt} failed, retry in {delay_s}s: {msg}")
                time.sleep_secs(delay_s)
                delay_s = delay_s * 2
            },
        }
    }
    return http.get(url)?
}

fn main() -> !void {
    let args: [str] = env.args()
    let url: str = args[0]
    let res: http.Response = fetch_retry(url)?
    print("status: {res.status}")
    print(res.body)
}

// ===== 6 =====
fn extension(name: str) -> str {
    let parts: [str] = str.split(name, ".")
    if len(parts) <= 1 {
        return "(none)"
    }
    let ext: str = parts[len(parts) - 1]
    return ".{ext}"
}

fn walk(dir: str, totals: {str: i64}) -> !{str: i64} {
    var acc: {str: i64} = totals
    let entries: [fs.Entry] = fs.list(dir)?
    for entry: fs.Entry in entries {
        if entry.name != "." {
            if entry.name != ".." {
                let child: str = fs.join(dir, entry.name)
                if entry.is_dir {
                    acc = walk(child, acc)?
                } else {
                    let ext: str = extension(entry.name)
                    let size: i64 = fs.size(child)?
                    let prev: i64 = map.get(acc, ext, 0)
                    acc = map.put(acc, ext, prev + size)
                }
            }
        }
    }
    return acc
}

fn main() -> !void {
    let empty: {str: i64} = {}
    let totals: {str: i64} = walk(".", empty)?
    for ext: str in map.keys(totals) {
        let bytes: i64 = map.get(totals, ext, 0)
        print("{ext}: {bytes}")
    }
}