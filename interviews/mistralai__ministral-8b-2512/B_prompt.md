Below is a program written in Rodeo, a programming language you have probably never seen before.

```
struct Repo { name: str, stars: i64, archived: bool }

fn top(repos: [Repo], min: i64) -> [Repo] {
    var out: [Repo] = []
    for r: Repo in repos where r.stars >= min && !r.archived {
        out.push(r)
    }
    return out
}

fn main() -> !void {
    let args: [str] = env.args()
    let path: str = args[1]
    let text: str = fs.read(path)?
    let repos: [Repo] = json.parse<[Repo]>(text)?
    let best: [Repo] = top(repos, 50)
    var total: i64 = 0
    for r: Repo in best {
        total = total + r.stars
        print("{r.name}: {r.stars}")
    }
    print("total stars: {total}")
}
```

1. Explain what this program does, line by line where useful, including what you think each piece of syntax means (for example !void, ?, where, let vs var).
2. Extend it with one new feature: also write the names of the selected repos to a file "top.txt", one name per line, and make the minimum star count configurable from a second command-line argument (default 50 if not given). Write the full extended program in Rodeo, staying consistent with the style of the snippet.
