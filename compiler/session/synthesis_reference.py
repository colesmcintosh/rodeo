"""Differential check for the standalone synthesis test. Use a trusted local oracle."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile


# Capture only translation units in this test's private cache, then forward
# the reference's original compiler arguments to the real local compiler.
WRAPPER = """#!/usr/bin/env python3
import os, pathlib, shutil, sys
root = pathlib.Path(os.environ["RODEO_CACHE"])
for arg in sys.argv[1:]:
    src = pathlib.Path(arg)
    if src.name == "out.c" and src.parent.parent == root:
        shutil.copyfile(src, root / ("input%d.c" % len(list(root.glob("input*.c")))))
os.execv(os.environ["REAL_CC"], [os.environ["REAL_CC"], *sys.argv[1:]])
"""


def main():
    test = Path(sys.argv[1]).resolve(strict=True)
    ref = Path(sys.argv[2]).resolve(strict=True)
    cc = shutil.which(os.environ.get("CC", "cc"))
    assert cc, "a local C compiler is required"
    runtime = Path(__file__).resolve().parents[2] / "crates/rodeo/runtime"
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp).resolve()
        cache = root / "cache"
        wrapper = root / "cc-probe"
        wrapper.write_text(WRAPPER)
        wrapper.chmod(0o700)
        env = dict(os.environ, CC=str(wrapper), REAL_CC=os.path.abspath(cc),
                   RODEO_CACHE=str(cache), TMPDIR=str(root))
        lines = ['print("once")', "fn inc(x: i64) -> i64 { return x + 1 }",
                 "let n: i64 = 1", "var m: i64 = 2", "m = inc(m)", "m + n", ":quit"]
        with subprocess.Popen([ref, "saddle", "--json"], cwd=root, env=env,
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE) as proc:
            try:
                stdout, _ = proc.communicate(("\n".join(lines) + "\n").encode(), timeout=60)
            except subprocess.TimeoutExpired:
                proc.kill()
                raise
            assert proc.returncode == 0
        replies = [json.loads(line) for line in stdout.splitlines()]
        assert len(replies) == 6 and all(row["ok"] for row in replies), replies
        assert [row["stdout"] for row in replies] == ["once\n", "", "", "", "", ""]
        assert replies[-1]["value"] == "4" and replies[-1]["type"] == "i64"

        def report(snap, display):
            parts = subprocess.check_output([test, "--report", snap, display]).split(b"\0")
            assert len(parts) == 6
            return parts[:-1], parts[-1]

        work = root / f"rodeo-saddle-{proc.pid}"
        epilogues, ast = report(work / "snap.bin", work / "result.txt")
        assert len(list(cache.glob("input*.c"))) == len(epilogues)
        for i, fragment in enumerate(epilogues):
            src = (cache / f"input{i}.c").read_bytes()
            assert fragment and src.count(fragment) == 1, (i, fragment, src)
        assert b"RdVal m = rd_i64(3);" in src and b"RdVal n = rd_i64(1);" in src

        # Compare the synthesized tree to a separately formatted fixture.
        # Its file spans differ from the synthetic spans checked in C.
        program = root / "fixture.rodeo"
        program.write_text(lines[1] + "\nfn main() -> !void {\nlet n: i64 = 1\n"
                           "var m: i64 = 3\nlet __repl_value: i64 = m + n\n}\n")
        subprocess.run([ref, "fmt", program], check=True, cwd=root, env=env)
        formatted = subprocess.check_output([test, "--formatted", program.read_text()])

        def shape(records):
            return re.sub(rb"^(?:[0-9]+ ){6}", b"", records, flags=re.MULTILINE)

        assert shape(ast) == shape(formatted), (ast, formatted)

        # Reuse the captured Rust-generated body, changing only the epilogue.
        # The new paths exercise quotes, backslashes, trigraphs and controls.
        snap = root / 'snap"\\??=\n8.bin'
        display = root / 'display\r\t??!9.txt'
        escaped, _ = report(snap, display)
        fixture = root / "fixture.c"
        fixture.write_bytes(src.replace(epilogues[-1], escaped[-1]))
        exe = root / "fixture"
        subprocess.run([cc, "-std=c11", "-O3", "-pthread", "-I", runtime, fixture,
                        runtime / "rodeo_rt.c", "-lm", "-o", exe], cwd=root, check=True)
        run = subprocess.run([exe], check=True, cwd=root, capture_output=True, timeout=10)
        assert not run.stdout and not run.stderr
        assert snap.read_bytes() == (work / "snap.bin").read_bytes()
        assert display.read_bytes() == (work / "result.txt").read_bytes() == b"4"
    print("Matched five frozen epilogues, formatted AST shape, snapshot and display bytes")


if __name__ == "__main__":
    main()
