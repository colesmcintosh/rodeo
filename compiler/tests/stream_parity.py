"""Compare the C stream probe with a reference Rodeo executable on Unix."""

import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


SPLIT = 'let xs: [str] = "a,b".split(",")\n'
LINES = r'let xs: [str] = "a\nb\n".lines()' + "\n"
LOOP = "for x: str in xs { print(x) }\n"
HIDDEN = """
fn extend(items: [str]) -> str {
    items.push("added")
    return items[2]
}
"""
# One split or lines source per program. Count emitted borrowed views too,
# since eliding an unused binding emits no loop at all.
CASES = [
    ("direct split", 'for x: str in "a,,b".split(",") where x != "" { print(x) }', "a\nb\n", 1),
    ("direct lines", r'for x: str in "a\nb\n".lines() { print(x) }', "a\nb\n", 1),
    ("iterate", SPLIT + LOOP, "a\nb\n", 1),
    ("iterate twice", LINES + LOOP + LOOP, "a\nb\na\nb\n", 2),
    ("unused", SPLIT + 'print("done")', "done\n", 0),
    ("index", SPLIT + "print(xs[1])", "b\n", 0),
    ("mutable", SPLIT.replace("let", "var") + "print(xs[0])", "a\n", 0),
    ("index lines", LINES + "print(xs[0])", "a\n", 0),
    ("index and iterate", SPLIT + "print(xs[1])\n" + LOOP, "b\na\nb\n", 0),
    ("push", SPLIT + 'xs.push("c")\nprint(xs[2])', "c\n", 0),
    ("write", SPLIT + 'xs[0] = "x"\nprint(xs[0])', "x\n", 0),
    ("alias", SPLIT + 'let ys: [str] = xs\nys[0] = "x"\nprint(xs[0])', "x\n", 0),
    ("group", SPLIT + "print((xs)[0])", "a\n", 0),
    ("group loop", SPLIT + "for x: str in (xs) { print(x) }", "a\nb\n", 0),
    ("shadow", SPLIT + 'if true { let xs: [str] = ["x"]\nprint(xs.join(":")) }\nprint(xs[1])',
     "x\nb\n", 0),
    ("return", SPLIT + "print(xs[1])\nreturn xs", "b\na\n", 0),
    ("method", LINES + 'print(xs.join("|"))', "a|b\n", 0),
    ("list", SPLIT + "let saved: [[str]] = [xs]\nprint(saved[0][1])", "b\n", 0),
    ("interpolation", SPLIT + 'print("{extend(xs)}")\nprint(xs[2])', "added\nadded\n", 0),
    ("escape", SPLIT + r'print("\{xs\}")' + "\nprint(xs[0])", "{xs}\na\n", 0),
    ("branch", SPLIT + 'if false {} else if true { print(xs[1]) }', "b\n", 0),
    ("match", SPLIT + 'match true { true => print(xs[0]), false => print(xs[1]) }', "a\n", 0),
]


def run(probe, rodeo, tmp):
    wrapper = tmp / "capture-cc"
    wrapper.write_text("""#!/bin/sh
set -eu
for path do
    case "$path" in
        */out.c) cp "$path" "$CAPTURE" ;;
    esac
done
exec "$REAL_CC" "$@"
""", encoding="utf-8")
    wrapper.chmod(0o700)
    env = dict(os.environ, CC=str(wrapper), REAL_CC=os.getenv("CC", "cc"),
               RODEO_CACHE=str(tmp / "cache"))
    for i, (name, body, expected, views) in enumerate(CASES):
        src = "fn main() -> !void {\n" + body + "\n}\n"
        if name == "interpolation":
            src += HIDDEN
        if name == "return":
            src = "fn parts() -> [str] {\n" + body + "\n}\nfn main() -> !void { let saved: [str] = parts()\nprint(saved[0]) }\n"
        path = tmp / f"{i}.rodeo"
        path.write_text(src, encoding="utf-8")
        binary, captured = tmp / f"prog{i}", tmp / f"{i}.c"
        result = subprocess.run([rodeo, "brand", path, "-o", binary], capture_output=True,
                                env=dict(env, CAPTURE=str(captured)), timeout=60)
        assert result.returncode == 0, (name, result.stderr)
        method, use = subprocess.check_output([probe, src], text=True, timeout=10).split()
        generated = captured.read_bytes()
        actual = tuple(generated.count(marker) for marker in
                       (b"rd_str_split(", b"rd_str_lines(", b"rd_str_split_local(", b".as.s.cap = 0;"))
        want = (int(use == "materialize" and method == "split"),
                int(use == "materialize" and method == "lines"),
                int(use == "indexed"), views if use == "iterate" else 0)
        assert actual == want and actual[-1] == views, (name, actual, want, generated)
        result = subprocess.run([binary], capture_output=True, timeout=10)
        assert (result.returncode, result.stdout, result.stderr) == (0, expected.encode(), b""), (
            name, result)
    print(f"{len(CASES)} generated C selections and executable outputs matched")


if __name__ == "__main__":
    with TemporaryDirectory() as directory:
        run(sys.argv[1], sys.argv[2], Path(directory))
