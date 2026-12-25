// ===== 1 =====

struct Repo {
    name: str,
    stargazers_count: i64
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

// Assumes fs.read_csv<T>(path) -> ![T] with header-based field mapping.
// Assumes fs.write(path, content) -> !void.

struct Sale {
    name: str,
    amount: f64
}

fn main() -> !void {
    let sales: [Sale] = fs.read_csv<Sale>("sales.csv")?
    var count: i64 = 0
    var total: f64 = 0.0

    for sale: Sale in sales {
        count = count + 1
        total = total + sale.amount
    }

    let summary: str = "Row count: {count}\nTotal amount: {total}\n"
    fs.write("summary.txt", summary)?
}

// ===== 3 =====

// Assumes proc.run(command) -> !proc.Output with stdout: str.
// Assumes str.lines(), str.split_once(separator), and list.push().
// split_once returns a pair with first and second fields.

struct Commit {
    hash: str,
    message: str
}

fn main() -> !void {
    let result: proc.Output = proc.run("git log --oneline -n 5")?
    var commits: [Commit] = []

    for line: str in result.stdout.lines() where line != "" {
        let parts: str.Pair = line.split_once(" ")?
        let commit: Commit = Commit {
            hash: parts.first,
            message: parts.second
        }
        commits.push(commit)
    }

    for commit: Commit in commits {
        print(commit.message)
    }
}

// ===== 4 =====

// Assumes env.args() -> [str] excluding the executable name.
// Assumes task.spawn(fn, arg) -> task.Handle<T>.
// Assumes task.join(handle) -> !T.
// Assumes http.get_timeout(url, milliseconds) -> !http.Response.
// Assumes http.Response.status: i64.
// Assumes !T can be matched directly using Ok and Err variants.

fn fetch_status(url: str) -> void {
    match http.get_timeout(url, 5000) {
        Ok(res: http.Response) => print("{url}: {res.status}"),
        Err(err: Error) => print("{url}: error: {err}"),
    }
}

fn main() -> !void {
    let urls: [str] = env.args()
    var handles: [task.Handle<void>] = []

    for url: str in urls {
        let handle: task.Handle<void> = task.spawn(fetch_status, url)
        handles.push(handle)
    }

    for handle: task.Handle<void> in handles {
        task.join(handle)?
    }
}

// ===== 5 =====

// Assumes env.args() -> [str] excluding the executable name.
// Assumes time.sleep(milliseconds) -> void.
// Assumes !T supports direct matching and returning an Error.
// Five retries follow the initial request, for at most six attempts.

fn fetch_with_retry(url: str) -> !http.Response {
    var delay_ms: i64 = 1000
    let retries: [i64] = [1, 2, 3, 4, 5]

    for retry: i64 in retries {
        match http.get(url) {
            Ok(res: http.Response) => return res,
            Err(err: Error) => {
                print("Request failed: {err}")
                print("Retry {retry}/5 in {delay_ms} ms")
                time.sleep(delay_ms)
                delay_ms = delay_ms * 2
            },
        }
    }

    return http.get(url)?
}

fn main() -> !void {
    let args: [str] = env.args()

    if args.len() > 0 {
        let url: str = args[0]
        let res: http.Response = fetch_with_retry(url)?
        print(res.body)
    } else {
        print("Usage: fetch <url>")
    }
}

// ===== 6 =====

// Assumes fs.walk(path) -> ![fs.Entry] recursively walks the tree.
// Assumes fs.Entry has is_file: bool, extension: str, and size: i64.
// Assumes extension excludes the dot and is empty for extensionless files.
// Assumes map.get_or(key, default), map.keys(), and indexed assignment.

fn main() -> !void {
    let entries: [fs.Entry] = fs.walk(".")?
    var totals: {str: i64} = {}

    for entry: fs.Entry in entries where entry.is_file {
        var ext: str = entry.extension

        if ext == "" {
            ext = "(no extension)"
        }

        let previous: i64 = totals.get_or(ext, 0)
        totals[ext] = previous + entry.size
    }

    for ext: str in totals.keys() {
        let bytes: i64 = totals[ext]
        print("{ext}: {bytes} bytes")
    }
}