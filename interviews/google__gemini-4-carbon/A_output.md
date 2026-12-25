// ===== 1 =====
struct Repo {
    name: str,
    stargazers_count: i64,
}

fn main() -> !void {
    let url: str = "https://api.github.com/users/colesmcintosh/repos"
    let res: http.Response = http.get(url)?
    let repos: [Repo] = json.parse<[Repo]>(res.body)?

    for repo: Repo in repos where repo.stargazers_count > 10 {
        print(repo.name)
    }
}

// ===== 2 =====
fn main() -> !void {
    let content: str = fs.read_text("sales.csv")?
    let lines: [str] = content.lines()

    var row_count: i64 = 0
    var total: f64 = 0.0

    for line: str in lines where line != "" && line != "name,amount" {
        let cols: [str] = line.split(",")
        let amount: f64 = cols[1].parse_f64()?
        row_count = row_count + 1
        total = total + amount
    }

    let report: str = "rows: {row_count}\ntotal: {total}\n"
    fs.write_text("summary.txt", report)?
}

// ===== 3 =====
struct Commit {
    hash: str,
    message: str,
}

fn main() -> !void {
    let out: proc.Output = proc.shell("git log --oneline -n 5")?
    let lines: [str] = out.stdout.lines()
    var commits: [Commit] = []

    for line: str in lines where line != "" {
        let parts: [str] = line.split_n(" ", 2)
        let commit: Commit = Commit {
            hash: parts[0],
            message: parts[1],
        }
        commits.push(commit)
    }

    for commit: Commit in commits {
        print(commit.message)
    }
}

// ===== 4 =====
struct UrlStatus {
    url: str,
    status: i64,
}

fn check_url(url: str) -> !UrlStatus {
    let timeout_ms: i64 = 5000
    let res: http.Response = http.get_timeout(url, timeout_ms)?
    return UrlStatus { url: url, status: res.status }
}

fn main() -> !void {
    let urls: [str] = env.args().slice_from(1)
    var handles: [task.Handle<UrlStatus>] = []

    for url: str in urls {
        let h: task.Handle<UrlStatus> = task.spawn<str, UrlStatus>(check_url, url)
        handles.push(h)
    }

    for h: task.Handle<UrlStatus> in handles {
        let item: UrlStatus = task.join<UrlStatus>(h)?
        print("{item.url}: {item.status}")
    }
}

// ===== 5 =====
fn fetch_with_backoff(url: str) -> !http.Response {
    let attempts: [i64] = [1, 2, 3, 4, 5]
    var delay_secs: i64 = 1

    for attempt: i64 in attempts {
        match http.try_get(url) {
            Ok(res: http.Response) => return res,
            Failed(msg: str) => {
                if attempt < 5 {
                    print("attempt {attempt} failed ({msg}), retrying in {delay_secs}s")
                    time.sleep_secs(delay_secs)
                    delay_secs = delay_secs * 2
                }
            },
        }
    }

    return http.get(url)?
}

fn main() -> !void {
    let url: str = "https://example.com"
    let res: http.Response = fetch_with_backoff(url)?
    print(res.body)
}

// ===== 6 =====
fn main() -> !void {
    let entries: [fs.Entry] = fs.walk(".")?
    var totals: {str: i64} = {}

    for entry: fs.Entry in entries where entry.is_file {
        let ext: str = entry.ext
        if totals.contains(ext) {
            totals[ext] = totals[ext] + entry.size
        } else {
            totals[ext] = entry.size
        }
    }

    for ext: str in totals.keys() {
        let size: i64 = totals[ext]
        print("{ext}: {size}")
    }
}