```r
// ===== 1 =====
fn fetch_repos() -> !void {
    let url: str = "https://api.github.com/users/colesmcintosh/repos"
    let res: http.Response = http.get(url)?
    let repos: [Repo] = json.parse<[Repo]>(res.body)?
    for repo: Repo in repos where repo.stars > 10 {
        print(repo.name)
    }
}

// ===== 2 =====
fn read_csv() -> !void {
    let file: str = "sales.csv"
    let lines: [str] = fs.read_lines(file)?
    let summary: {count: i64, total: i64} = {count: 0, total: 0}
    for line: str in lines {
        let parts: [str] = line.split(',')
        let name: str = parts[0]
        let amount: i64 = parts[1].parse()?
        summary.count += 1
        summary.total += amount
    }
    let file: str = "summary.txt"
    fs.write(file, "count: {summary.count}, total: {summary.total}")
}

// ===== 3 =====
fn run_git_log() -> !void {
    let cmd: str = "git log --oneline -n 5"
    let output: str = proc.run(cmd)?
    let lines: [str] = output.split('\n')
    for line: str in lines {
        let parts: [str] = line.split(' ')
        let hash: str = parts[0]
        let message: str = parts[1..].join(' ')
        print(message)
    }
}

// ===== 4 =====
fn fetch_urls(urls: [str]) -> !void {
    for url: str in urls {
        let res: http.Response = http.get(url, timeout: 5)?
        print(url, ":", res.status)
    }
}

// ===== 5 =====
fn fetch_url(url: str) -> !void {
    let retries: i64 = 5
    let backoff: [i64] = [1, 2, 4, 8, 16]
    for i: i64 in 0..retries {
        let res: http.Response = http.get(url, timeout: backoff[i])?
        if res.status == 200 {
            return
        }
    }
    panic("Failed to fetch URL")
}

// ===== 6 =====
fn walk_dir() -> !void {
    let dir: str = "."
    let files: [str] = fs.read_dir(dir)?
    let sizes: { [str]: i64 } = {}
    for file: str in files {
        let path: str = dir + "/" + file
        let size: i64 = fs.size(path)?
        let ext: str = file.split('.').last()
        if ext != "" {
            sizes[ext] += size
        }
    }
    for (ext, size) in sizes {
        print(ext, ":", size)
    }
}
```