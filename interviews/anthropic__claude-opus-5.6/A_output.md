```
// Names marked "assumed" are not specified in the v0 primer.
// Assumed throughout:
//   - a !T value can be matched with Ok(v: T) / Err(e: Error), and Error has .msg: str
//   - fail(msg: str) builds an Error to return from a !T function
//   - str methods: .lines(), .split(sep), .trim(), .parse_f64() -> !f64
//   - list methods: .len(), .slice(start), .join(sep)

// ===== 1 =====
struct Repo { name: str, stargazers_count: i64 }

fn main() -> !void {
    let res: http.Response = http.get("https://api.github.com/users/colesmcintosh/repos")?
    let repos: [Repo] = json.parse<[Repo]>(res.body)?
    for repo: Repo in repos where repo.stargazers_count > 10 {
        print(repo.name)
    }
}

// ===== 2 =====
// assumed: fs.read(path) -> !str, fs.write(path, text) -> !void
fn main() -> !void {
    let text: str = fs.read("sales.csv")?
    let lines: [str] = text.lines()
    var count: i64 = 0
    var total: f64 = 0.0

    // slice(1) skips the header row
    for line: str in lines.slice(1) where line.trim() != "" {
        // amount is the last column, so commas inside name are harmless
        let fields: [str] = line.split(",")
        let amount: f64 = fields[fields.len() - 1].trim().parse_f64()?
        count = count + 1
        total = total + amount
    }

    fs.write("summary.txt", "rows: {count}\ntotal: {total}\n")?
}

// ===== 3 =====
// assumed: proc.run(cmd) -> !proc.Output, with .stdout: str; nonzero exit is an Error
struct Commit { hash: str, message: str }

fn parse_commit(line: str) -> Commit {
    let parts: [str] = line.split(" ")
    return Commit { hash: parts[0], message: parts.slice(1).join(" ") }
}

fn main() -> !void {
    let out: proc.Output = proc.run("git log --oneline -n 5")?
    var commits: [Commit] = []
    for line: str in out.stdout.lines() where line.trim() != "" {
        commits.push(parse_commit(line))    // assumed: list .push(item)
    }
    for commit: Commit in commits {
        print(commit.message)
    }
}

// ===== 4 =====
// assumed: env.args() -> [str], excluding the program name
// assumed: http.get_timeout(url, seconds) -> !http.Response, with .status: i64
// assumed: task.map(items, f) runs f concurrently and returns results in input order
fn check(url: str) -> str {
    match http.get_timeout(url, 5) {
        Ok(res: http.Response) => return "{url}: {res.status}",
        Err(e: Error) => return "{url}: error: {e.msg}",
    }
}

fn main() -> !void {
    let urls: [str] = env.args()
    let results: [str] = task.map(urls, check)
    for line: str in results {
        print(line)
    }
}

// ===== 5 =====
// assumed: time.sleep(seconds), http.Response.status: i64
fn fetch(url: str) -> !http.Response {
    let res: http.Response = http.get(url)?
    if res.status >= 400 { return fail("HTTP status {res.status}") }
    return res
}

fn fetch_with_retry(url: str) -> !http.Response {
    // 5 attempts in total: one before each delay, plus a final one
    let delays: [i64] = [1, 2, 4, 8]
    for delay: i64 in delays {
        match fetch(url) {
            Ok(res: http.Response) => return res,
            Err(e: Error) => {
                print("request failed: {e.msg}; retrying in {delay}s")
                time.sleep(delay)
            },
        }
    }
    return fetch(url)
}

fn main() -> !void {
    let res: http.Response = fetch_with_retry("https://example.com")?
    print(res.body)
}

// ===== 6 =====
// assumed: fs.walk(dir) -> ![fs.Entry], recursive, with .path: str, .size: i64, .is_file: bool
// assumed: fs.ext(path) -> str, returning "" when there is no extension
// assumed: map .get_or(key, default), .keys(), and assignment by key
fn main() -> !void {
    var totals: {str: i64} = {}
    let entries: [fs.Entry] = fs.walk(".")?

    for entry: fs.Entry in entries where entry.is_file {
        var ext: str = fs.ext(entry.path)
        if ext == "" { ext = "(none)" }
        totals[ext] = totals.get_or(ext, 0) + entry.size
    }

    for ext: str in totals.keys() {
        let bytes: i64 = totals.get_or(ext, 0)
        print("{ext}: {bytes}")
    }
}
```