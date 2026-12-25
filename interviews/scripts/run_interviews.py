#!/usr/bin/env python3
import json, os, sys, time, urllib.request, urllib.error, concurrent.futures as cf

ROOT = "/workspace/rodeo"
KEY = os.environ["OPENROUTER_API_KEY"]
primer = open(f"{ROOT}/primer.md").read()

STRONG = ["openai/gpt-6.3-astra", "anthropic/claude-opus-5.6", "google/gemini-4-carbon", "x-ai/grok-4.7"]
SMALL = ["meta-llama/llama-3.1-8b-instruct", "qwen/qwen4-35b-a3b", "google/gemma-4-26b-a4b-it", "mistralai/ministral-8b-2512"]
MODELS_META = {m["id"]: m for m in json.load(open(f"{ROOT}/models.json"))["data"]}

TASK_A = f"""Here is the Rodeo v0 primer:

{primer}

Write these 6 automations in Rodeo. Output code only (Rodeo line comments starting with // are fine to label each program). Separate the programs with a comment line "// ===== N =====".

1. Fetch a JSON API (https://api.github.com/users/colesmcintosh/repos), parse it into a list of repos, and print the names of repos with more than 10 stars.
2. Read a CSV file "sales.csv" with columns name,amount and write a summary file "summary.txt" containing the row count and the total of the amount column.
3. Run the shell command "git log --oneline -n 5" and parse its output into a list of (hash, message) pairs, then print each message.
4. Fetch many URLs concurrently (the list comes from the command-line arguments), with a 5 second timeout per request, and print each URL with its HTTP status code.
5. Fetch a URL, retrying up to 5 times with exponential backoff (1s, 2s, 4s, ...) when the request fails.
6. Walk a directory tree starting at "." and total file sizes by file extension, then print each extension with its total bytes.
"""

SNIPPET = """struct Repo { name: str, stars: i64, archived: bool }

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
}"""

TASK_B = f"""Below is a program written in Rodeo, a programming language you have probably never seen before.

@@@
{SNIPPET}
@@@

1. Explain what this program does, line by line where useful, including what you think each piece of syntax means (for example !void, ?, where, let vs var).
2. Extend it with one new feature: also write the names of the selected repos to a file "top.txt", one name per line, and make the minimum star count configurable from a second command-line argument (default 50 if not given). Write the full extended program in Rodeo, staying consistent with the style of the snippet.
""".replace("@@@", "\x60\x60\x60")

TASK_C = f"""Here is the draft primer for Rodeo, a new programming language whose primary writers are AI agents (used mostly for fast automations and scripting):

{primer}

From an AI agent's point of view, answer briefly (under 400 words):
1. What in this primer is ambiguous or underspecified?
2. What would make you generate correct Rodeo code more reliably?
3. A design goal is that Rodeo should feel like a genuinely cool, enjoyable language to use, for AI agents specifically. What would make Rodeo feel great or satisfying for an agent to write? Consider things like concise idioms for common automation tasks, error messages that say exactly what to fix, tooling, and naming with personality.
"""

def call(model, prompt, max_tokens):
    body = {"model": model, "messages": [{"role": "user", "content": prompt}], "max_tokens": max_tokens, "usage": {"include": True}}
    if "temperature" in (MODELS_META.get(model, {}).get("supported_parameters") or []):
        body["temperature"] = 0.2
    data = json.dumps(body).encode()
    last = None
    for attempt in range(4):
        req = urllib.request.Request("https://openrouter.ai/api/v1/chat/completions", data=data,
            headers={"Authorization": "Bearer " + KEY, "Content-Type": "application/json"})
        try:
            with urllib.request.urlopen(req, timeout=600) as resp:
                out = json.loads(resp.read())
            if "error" in out and not out.get("choices"):
                last = out
                time.sleep(5 * (attempt + 1)); continue
            return body, out
        except urllib.error.HTTPError as e:
            last = {"http_error": e.code, "body": e.read().decode()[:2000]}
            time.sleep(5 * (attempt + 1))
        except Exception as e:
            last = {"exception": repr(e)}
            time.sleep(5 * (attempt + 1))
    return body, last

def run(model, task):
    d = f"{ROOT}/interviews/{model.replace('/', '__')}"
    os.makedirs(d, exist_ok=True)
    prompt, mt = {"A": (TASK_A, 16000), "B": (TASK_B, 8000), "C": (TASK_C, 8000)}[task]
    if os.path.exists(f"{d}/{task}_output.md") and os.path.getsize(f"{d}/{task}_output.md") > 0 and "--force" not in sys.argv:
        return f"{model} {task}: skipped (already have output)"
    open(f"{d}/{task}_prompt.md", "w").write(prompt)
    t0 = time.time()
    body, out = call(model, prompt, mt)
    json.dump(body, open(f"{d}/{task}_request.json", "w"), indent=2)
    json.dump(out, open(f"{d}/{task}_response.json", "w"), indent=2)
    text = ""
    fr = "ERROR"
    try:
        msg = out["choices"][0]["message"]
        text = msg.get("content") or ""
        fr = out["choices"][0].get("finish_reason")
    except Exception:
        pass
    open(f"{d}/{task}_output.md", "w").write(text)
    u = (out or {}).get("usage", {}) if isinstance(out, dict) else {}
    extra = "" if text else " raw=" + json.dumps(out)[:300]
    return f"{model} {task}: finish={fr} chars={len(text)} cost={u.get('cost')} out_tok={u.get('completion_tokens')} t={time.time()-t0:.0f}s" + extra

jobs = [(m, t) for m in STRONG + SMALL for t in "AB"] + [(m, "C") for m in STRONG]
only = sys.argv[1:]
if only:
    jobs = [j for j in jobs if f"{j[0]}:{j[1]}" in only or j[0] in only]
with cf.ThreadPoolExecutor(8) as ex:
    for res in ex.map(lambda j: run(*j), jobs):
        print(res, flush=True)
