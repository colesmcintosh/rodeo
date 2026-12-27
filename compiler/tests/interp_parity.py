"""Compare C deferral and ordered append choices with frozen Rodeo on Unix."""

import json
import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory


def fixtures():
    # D means defer, K means keep. Each following letter denotes the prefix
    # of one template expected to be appended directly to out.
    append = "out = out + piece\nprint(out)"
    for name, body, plan, stdout in [
        ("unused", 'print("ok")', "D", "ok\n"),
        ("append", append, "DP", "P7\n"),
        ("group", 'out = ((out) + (piece + "A{5}")) + (piece)\nprint(out)', "DPAP", "P7A5P7\n"),
        ("twice", "out = out + piece\n" + append, "DPP", "P7P7\n"),
        ("print", "print(piece)\n" + append, "K", "P7\nP7\n"),
        ("list", "let items: [str] = [piece]\nprint(items[0])", "K", "P7\n"),
        ("alias", "let copy: str = piece\nprint(copy)", "K", "P7\n"),
        ("method", "out = out + piece.trim()\nprint(out)", "K", "P7\n"),
        ("different", "out = piece + out\nprint(out)", "K", "P7\n"),
        ("branch", "if false { print(piece) }\n" + append, "K", "P7\n"),
        ("nested", 'print(piece)\nprint("got {piece}")', "K", "P7\ngot P7\n"),
        ("reassign", 'piece = "Q{8}"\n' + append, "K", "Q8\n"),
        ("direct", 'out = out + "A{5}" + piece + "B{3}"\nprint(out)', "DAPB", "A5P7B3\n"),
        ("escaped", append, "K", "{7}\n"),
        ("effect", "out = out + piece + piece\nprint(out)", "DPP", "tick\ntick\nP7P7\n"),
        ("division", append, "DP", ""),
        ("hidden", 'print("got {piece}")', "D", ""),
    ]:
        text = {"escaped": r"\{7\}", "effect": "P{tick()}", "division": "P{10 / 0}"}.get(name, "P{7}")
        keyword = "var" if name == "reassign" else "let"
        src = (f'fn main() -> void {{\n{keyword} piece: str = "{text}"\n'
               f'var out: str = ""\n{body}\n}}\n')
        if name == "effect":
            src += 'fn tick() -> i64 { print("tick")\nreturn 7 }\n'
        yield name, src, plan, stdout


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
    programs = 0
    for name, src, plan, stdout in fixtures():
        path = tmp / f"{name}.rodeo"
        path.write_text(src, encoding="utf-8")
        binary, captured = tmp / name, tmp / f"{name}.c"
        result = subprocess.run([rodeo, "brand", path, "-o", binary], capture_output=True,
                                env=dict(env, CAPTURE=str(captured)), timeout=60)
        assert captured.exists(), (name, result.stderr)
        emitted = captured.read_text(encoding="utf-8")
        actual = "K" if "RdVal piece =" in emitted else "D"
        actual += "".join(re.findall(r'out = rd_str_append_bytes\(out, "(.)", 1\)', emitted))
        predicted = subprocess.check_output([probe, src], text=True, timeout=10)
        assert predicted == actual == plan, (name, predicted, actual, plan, emitted)
        if name == "hidden":
            # Known frozen bug: the only use is inside another interpolation.
            assert result.returncode == 1 and b"E0402" in result.stderr, result
            assert "rd_str_of(piece)" in emitted
            continue
        assert result.returncode == 0, (name, result.stderr)
        result = subprocess.run([binary], capture_output=True, timeout=10)
        error = b"error: division by zero\n" if name == "division" else b""
        assert (result.returncode, result.stdout, result.stderr) == (
            int(bool(error)), stdout.encode(), error), (name, result)
        programs += 1
    # A retained binding has a use outside the parsed function. The frozen
    # compiler drops it. The C suite tests opting out of deferral in this case.
    captured = tmp / "repl.c"
    result = subprocess.run([rodeo, "repl", "--json"], input=b'let piece: str = "P{7}"\n',
                            capture_output=True, env=dict(env, CAPTURE=str(captured)), timeout=60)
    assert json.loads(result.stdout)["diagnostics"][0]["code"] == "E0402", result
    emitted = captured.read_bytes()
    assert b"__repl_vals[] = {piece}" in emitted and b"RdVal piece =" not in emitted
    print(f"{programs} executable results matched and both frozen missing-binding errors reproduced")


if __name__ == "__main__":
    with TemporaryDirectory() as directory:
        run(sys.argv[1], sys.argv[2], Path(directory))
