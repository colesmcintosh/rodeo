"""Unix snapshot and native continuation checks using the frozen REPL."""

import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


def snapshot(root, cli, statement):
    # One input per session. The frozen REPL cannot restore these bindings.
    with TemporaryDirectory(dir=root) as tmp:
        env = dict(os.environ, TMPDIR=tmp, RODEO_CACHE=str(root / "cache"))
        r = subprocess.run([cli, "repl", "--json"], env=env, capture_output=True,
                           input=(statement + "\n:quit\n").encode(), timeout=60, check=True)
        assert not r.stderr and json.loads(r.stdout)["ok"], (statement, r)
        path, = Path(tmp).glob("rodeo-saddle-*/snap.bin")
        return path.read_bytes()


def run(root, probe, cli):
    cases = [
        ("f64", 'f64.parse("inf")?', "v0 > 0.0"),
        ("f64", '"-infinity".to_f64()?', "v1 < 0.0"),
        ("f64", 'f64.parse("nan")?', "v2 != v2"),
        ("f64", 'f64.parse("-nan")?', "v3 != v3"),
        ("f64", 'f64.parse("nan(0x42)")?', "v4 != v4"),
        ("!f64", 'f64.parse("-inf")', "v5? < 0.0"),
        ("[f64]", '[f64.parse("inf")?, f64.parse("nan")?]', "v6[1] != v6[1]"),
        ("{str: f64}", '{"k": f64.parse("-inf")?}', 'v7["k"] < 0.0'),
        ("f64", 'json.parse<f64>("1e309")?', "v8 > 0.0"),
    ]
    statements = []
    for i, (ty, value, condition) in enumerate(cases):
        name = f"v{i}"
        binding = f"let {name}: {ty} = "
        src = f"struct Fixture {{ value: {ty} }}"
        before = snapshot(root, cli, binding + value)
        out = subprocess.run([probe, src, name], input=before, capture_output=True,
                             check=True, timeout=10)
        text = out.stdout.decode()
        assert text.startswith("Fixture { value: ") and text.endswith(" }"), text
        restored = binding + text[len("Fixture { value: "):-2]
        assert "f64.parse(" in restored and not out.stderr, out
        assert snapshot(root, cli, restored) == before, (value, restored)
        statements.extend([restored, f"print(str({condition}))"])

    # Compile the restored bindings in the same !void context as session_main.
    path = root / "continuation.rodeo"
    path.write_text("fn main() -> !void {\n" + "\n".join(statements) + "\n}\n", encoding="utf-8")
    result = subprocess.run([cli, "ride", path], capture_output=True, timeout=60,
                            env=dict(os.environ, RODEO_CACHE=str(root / "cache")), check=True)
    assert result.stdout == b"true\n" * len(cases) and not result.stderr, result
    print(len(cases), "nonfinite snapshots restored byte for byte and executed")


if __name__ == "__main__":
    with TemporaryDirectory() as work:
        run(Path(work), sys.argv[1], sys.argv[2])
