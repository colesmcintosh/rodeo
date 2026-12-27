"""Compare the explicit accepted-input fixture with a trusted frozen CLI."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def main():
    records = subprocess.check_output([sys.argv[1], "--report"]).split(b"\0")
    value, defs, source, empty_defs, empty_source, typed_defs, end = records
    assert end == b""
    ref = Path(sys.argv[2]).resolve(strict=True)
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        env = dict(os.environ, TMPDIR=tmp, RODEO_CACHE=str(root / "cache"))

        def run(*lines):
            data = "".join(json.dumps({"input": line}, ensure_ascii=False) + "\n"
                           for line in (*lines, ":quit"))
            p = subprocess.run([ref, "saddle", "--json"], input=data.encode(),
                               cwd=root, env=env, capture_output=True, timeout=60)
            assert p.returncode == 0, p.stderr
            results = [json.loads(line) for line in p.stdout.splitlines()]
            assert len(results) == len(lines), p.stdout
            return results

        rows = run("  fn inc(x: i64) -> i64 {\n    return x + 1\n  }  ",
                   "let n: i64 = inc(2)", "  var m: i64 = n  ", "m = m + 5",
                   "fn id(v: i64) -> i64 { return v }", "m", ":save before.rodeo",
                   "let n: i64 = 9", "fn inc(x: i64) -> i64 { return x }",
                   "let bad: i64 = false", "m = false", "1 / 0",
                   ":defs", ":save after.rodeo", ":reset", ":defs", ":save empty.rodeo")
        assert all(r["ok"] for r in rows[:7] + rows[12:]), rows
        assert rows[5]["value"].encode() == value
        assert [r["diagnostics"][0]["code"] for r in rows[7:11]] == [
            "E0260", "E0204", "E0301", "E0301"]
        assert not any(r["ok"] for r in rows[7:12])
        assert not rows[11]["diagnostics"] and rows[11]["type"] == "i64"
        assert rows[12]["value"].encode() == defs
        assert rows[15]["value"].encode() == empty_defs
        assert (root / "before.rodeo").read_bytes() == source
        assert (root / "after.rodeo").read_bytes() == source
        assert (root / "empty.rodeo").read_bytes() == empty_source

        (root / "from-c.rodeo").write_bytes(source)
        loaded = run(":load from-c.rodeo", "n", "m")
        assert all(r["ok"] for r in loaded), loaded
        assert loaded[1]["value"] == "3" and loaded[2]["value"].encode() == value
        types = run("struct Row { x: i64 }", "let rows: {str: [Row]} = {}",
                    "struct Row { y: bool }", "enum Row { R }",
                    "fn Row() -> i64 { return 2 }", ":defs")
        assert all(r["ok"] for r in types[:2] + types[3:]), types
        assert not types[2]["ok"] and types[2]["diagnostics"][0]["code"] == "E0201"
        assert types[-1]["value"].encode() == typed_defs
    print("Frozen session matched definitions, saves, rejected inputs, reset and reload")


if __name__ == "__main__":
    main()
