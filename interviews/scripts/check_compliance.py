#!/usr/bin/env python3
# Heuristic compliance checks over interview A outputs (and B extensions). Not a parser; results are reviewed by hand.
import re, os, json, glob
ROOT = "/workspace/rodeo/interviews"

def code_of(text):
    # strip markdown fences markers only
    return "\n".join(l for l in text.splitlines() if not l.strip().startswith("\x60\x60\x60"))

def strip_strings_comments(line):
    line = re.sub(r'"(?:\\.|[^"\\])*"', '""', line)
    line = re.sub(r"'(?:\\.|[^'\\])*'", "''", line)
    line = re.sub(r"//.*$", "", line)
    return line

def analyze(text):
    code = code_of(text)
    lines = code.splitlines()
    r = {}
    semis = []
    for i, l in enumerate(lines, 1):
        c = strip_strings_comments(l)
        if ";" in c:
            semis.append(i)
    r["semicolon_lines"] = len(semis)
    binds = re.findall(r"^\s*(let|var)\s+([A-Za-z_]\w*)\s*(:[^=\n]+)?=", code, re.M)
    r["bindings"] = len(binds)
    r["bindings_untyped"] = sum(1 for b in binds if not b[2])
    r["let_mut"] = len(re.findall(r"\blet\s+mut\b", code))
    fors = re.findall(r"\bfor\s+(\(?[^\n]*?)\s+in\s", code)
    r["for_loops"] = len(fors)
    r["for_untyped"] = sum(1 for f in fors if ":" not in f)
    r["for_tuple_pattern"] = sum(1 for f in fors if f.strip().startswith("("))
    r["where_clauses"] = len(re.findall(r"\bfor\b[^\n{]*\bin\b[^\n{]*\bwhere\b", code))
    fns = re.findall(r"\bfn\s+([A-Za-z_]\w*)\s*\(([^)]*)\)\s*(->\s*[^\s{]+)?", code)
    r["fns"] = len(fns)
    r["fns_no_return_type"] = sum(1 for f in fns if not f[2])
    params_untyped = 0; params = 0
    for name, ps, ret in fns:
        for p in [p.strip() for p in ps.split(",") if p.strip()]:
            params += 1
            if ":" not in p: params_untyped += 1
    r["params"] = params; r["params_untyped"] = params_untyped
    r["question_marks"] = len(re.findall(r"\?(\s|$|\))", code))
    r["bang_returns"] = len(re.findall(r"->\s*!\w", code))
    r["compound_assign"] = len(re.findall(r"[^\s=!<>+\-*/]\s*(\+=|-=|\*=|/=)", code))
    r["closures"] = sorted(set(re.findall(r"\|[A-Za-z_,:\s]*\||\bfn\s*\([^)]*\)\s*->|async\s*\{|\.then\(|\.map\(|\.filter", code)))
    r["rust_turbofish"] = len(re.findall(r"::\s*<", code))
    r["single_quote_strings"] = len(re.findall(r"'[^'\n]*'", code))
    r["range_loops"] = len(re.findall(r"\bin\s+\S+\.\.\S*", code))
    r["while_or_loop"] = len(re.findall(r"^\s*(while|loop)\b", code, re.M))
    r["ternary"] = len(re.findall(r"\?[^?\n]*:", code))
    r["catch"] = len(re.findall(r"\bcatch\b|\btry\b", code))
    r["match_arms_Err"] = len(re.findall(r"\bErr\s*\(", code))
    r["match_arms_Failed"] = len(re.findall(r"\bFailed\s*\(", code))
    r["match_arms_Error"] = len(re.findall(r"\bError\s*\(", code))
    r["error_construct"] = sorted(set(re.findall(r"(?:return|=)\s*(fail|Error|Err|error\.new|Failed)\s*\(", code)))
    return r

out = {}
for d in sorted(glob.glob(f"{ROOT}/*/")):
    m = os.path.basename(d.rstrip("/"))
    for t in "AB":
        p = f"{d}{t}_output.md"
        if os.path.exists(p) and os.path.getsize(p) > 0:
            text = open(p).read()
            if t == "B":
                blocks = re.findall(r"\x60\x60\x60[^\n]*\n(.*?)\x60\x60\x60", text, re.S)
                cands = [b for b in blocks if "fn main" in b and "top.txt" in b]
                text = cands[-1] if cands else text
            out[f"{m}/{t}"] = analyze(text)
json.dump(out, open(f"{ROOT}/checks.json", "w"), indent=1)
keys = ["semicolon_lines","bindings","bindings_untyped","let_mut","for_loops","for_untyped","where_clauses","fns","fns_no_return_type","params_untyped","question_marks","compound_assign","closures","rust_turbofish","single_quote_strings","range_loops","while_or_loop","ternary","catch","match_arms_Err","match_arms_Failed","match_arms_Error","error_construct"]
print("key".ljust(20) + " ".join(k.split("/")[0][:9].rjust(9) + "/" + k.split("/")[1] for k in out))
for key in keys:
    print(key.ljust(20) + " ".join(str(out[k][key])[:11].rjust(11) for k in out))
