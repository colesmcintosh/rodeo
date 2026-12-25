```
// ===== 1. Fetch GitHub repos and print names with >10 stars =====
fn main() -> !void {
    let repos: ![[Repo]] = http.get("https://api.github.com/users/colesmcintosh/repos")?
        .then(|res| json.parse<[Repo]>(res.body))?;

    for repo in repos where repo.stars > 10 {
        print("{repo.name}\n");
    }
}

struct Repo { name: str, stars: i64 }

// ===== 2. Process CSV sales data and write summary =====
fn main() -> !void {
    let csv: str = fs.read("sales.csv")?;
    let rows: ![[str]] = csv.split("\n")
        .map(|line| line.split(",").collect())
        .collect();

    let count: i64 = rows.len() - 1; // skip header
    let total: f64 = rows[1..]
        .map(|row| row[1].parse::<f64>())
        .filter_map(|x| x.ok())
        .sum();

    fs.write("summary.txt", format!("Row count: {}\nTotal amount: {}\n", count, total))?;
}

// ===== 3. Parse git log and print messages =====
fn main() -> !void {
    let output: str = proc.run("git log --oneline -n 5")?;
    let commits: ![[str]] = output.split("\n")
        .map(|line| line.split(" ").collect())
        .collect();

    for commit in commits {
        print("{commit[1]}\n");
    }
}

// ===== 4. Concurrent URL fetches with timeout =====
fn main() -> !void {
    let urls: [str] = proc.args()?;

    let tasks: [task] = urls.map(|url| {
        task.spawn(async {
            let res: !http.Response = http.get_with_timeout(url, 5000)?;
            print("{url} -> {res.status_code}\n");
        })
    });

    task.join_all(tasks)?;
}

// ===== 5. Fetch URL with exponential backoff retries =====
fn main() -> !void {
    let url: str = proc.args()[0]?;

    let delays: [i64] = [1000, 2000, 4000, 8000, 16000];
    let mut attempt: i64 = 0;

    loop {
        let res: !http.Response = http.get(url)?;
        print("Success after {} attempts\n", attempt + 1);
        break;
    } catch {
        if attempt >= delays.len() {
            panic!("Max retries reached");
        }
        time.sleep(delays[attempt]);
        attempt += 1;
    }
}

// ===== 6. Directory tree file size analysis =====
fn main() -> !void {
    let entries: ![[fs.Entry]] = fs.walk(".")?;

    let mut sizes: {str: i64} = {};
    for entry in entries {
        if entry.is_file() {
            let size: i64 = entry.size();
            let ext: str = entry.path().split(".").last()?.to_str()?;
            sizes[ext] = sizes.get(ext, 0) + size;
        }
    }

    for (ext, total) in sizes {
        print("{ext}: {total} bytes\n");
    }
}
```