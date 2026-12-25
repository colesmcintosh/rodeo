// 1. Fetch GitHub repos and filter by stars
fn main() -> !void {
    let url: str = "https://api.github.com/users/colesmcintosh/repos"
    let res: http.Response = http.get(url)?
    let repos: [Repo] = json.parse<[Repo]>(res.body)?

    for repo: Repo in repos where repo.stars > 10 {
        print("{repo.name}")
    }
}

// ===== 1 =====

// 2. CSV Sales Summary
fn main() -> !void {
    let content: str = fs.read("sales.csv")?
    let lines: [str] = content.split("\n") // Assuming split exists in str
    
    let mut count: i64 = 0
    let mut total: f64 = 0.0

    // Skip header
    for i: i64 in 1..lines.len() {
        let line: str = lines[i]
        if line == "" { continue }
        
        let parts: [str] = line.split(",")
        let amount: f64 = f64.parse(parts[1])?
        
        total = total + amount
        count = count + 1
    }

    let summary: str = "Count: {count}\nTotal: {total}"
    fs.write("summary.txt", summary)?
}

// ===== 2 =====

// 3. Parse Git Log
fn main() -> !void {
    let res: proc.Result = proc.run("git log --oneline -n 5")?
    let output: str = res.stdout
    let lines: [str] = output.split("\n")

    struct GitCommit { hash: str, msg: str }

    for line: str in lines where line != "" {
        let parts: [str] = line.split(" ", 2)
        let commit: GitCommit = { hash: parts[0], msg: parts[1] }
        print("{commit.msg}")
    }
}

// ===== 3 =====

// 4. Concurrent URL Fetcher with Timeout
fn main() -> !void {
    let urls: [str] = env.args() // Assume args returns list of strings
    let mut tasks: [task.Handle] = []

    for url: str in urls {
        let t: task.Handle = task.spawn(fn(u: str) -> !void {
            let res: !http.Response = http.get_with_timeout(u, 5)
            match res {
                Ok(resp) => print("{u}: {resp.status}"),
                Failed(_) => print("{u}: Failed/Timeout"),
            }
        }, url)?
        tasks = tasks.push(t)
    }

    for t: task.Handle in tasks {
        t.await()?
    }
}

// ===== 4 =====

// 5. Fetch with Exponential Backoff
fn main() -> !void {
    let url: str = "https://api.example.com/data"
    let mut attempt: i64 = 0
    let mut delay: f64 = 1.0
    let mut success: bool = false

    while attempt < 5 {
        let res: !http.Response = http.get(url)
        match res {
            Ok(resp) => {
                print("Success: {resp.status}")
                success = true
                break
            }
            Failed(_) => {
                attempt = attempt + 1
                if attempt < 5 {
                    time.sleep(delay)
                    delay = delay * 2.0
                }
            }
        }
    }

    if !success {
        print("Failed after 5 attempts")
    }
}

// ===== 5 =====

// 6. Directory Walk and Size by Extension
fn main() -> !void {
    let mut ext_map: {str: i64} = {}
    let mut walk: [fs.FileInfo] = fs.walk_dir(".")?

    for file: fs.FileInfo in walk where file.is_file {
        let ext: str = file.extension // e.g., ".txt"
        let size: i64 = file.size
        
        let current: i64 = if ext in ext_map { ext_map[ext] } else { 0 }
        ext_map[ext] = current + size
    }

    for ext: str in ext_map {
        print("{ext}: {ext_map[ext]} bytes")
    }
}

// ===== 6 =====