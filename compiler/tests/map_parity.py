"""Compare the C matcher with frozen Rodeo helper selection and program results."""

import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory


def fixtures():
    tests = Path("crates/rodeo/tests/run.rs").read_text(encoding="utf-8")
    for name, output in [
        ("ride_map_updates_preserve_order_aliases_and_eager_defaults",
         "a 5\ni 5\nq 3\ny 3\nb 3\nc 3\nd 3\n42 39 -39 50\n"),
        ("map_update_requires_matching_bindings_and_a_simple_operand", ""),
    ]:
        match = re.search(r"fn " + name + r'\(\) \{.*?let src = r#"(.*?)"#;', tests, re.S)
        assert match, name
        yield name, match[1], output, ""

    yield "ops", """
fn main() -> void {
    let m: {i64: i64} = {}
    let k: i64 = 1
    m.set(k, m.get_or(k, 7) * 6)
    m.set(k, m.get_or(k, 0) / 3)
    m.set(k, m.get_or(k, 0) % 5)
    let flags: {i64: bool} = {}
    flags.set(k, flags.get_or(k, false) == false)
    flags.set(k, flags.get_or(k, false) != true)
    flags.set(k, flags.get_or(k, false) && true)
    let fs: {i64: f64} = {}
    fs.set(k, fs.get_or(k, 2.0) + 0.5)
    print("{m[k]} {flags[k]} {fs[k]}")
}
""", "4 false 2.5\n", ""

    yield "effects", """
fn change(m: {i64: i64}, k: i64) -> i64 {
    print("change")
    m.set(k, 40)
    return 2
}
fn main() -> void {
    let m: {i64: i64} = {}
    let k: i64 = 1
    m.set(k, 7)
    m.set(k, m.get_or(k, 0) + change(m, 2))
    print("{m[k]} {m[2]}")
    m.set(k, m.get_or(k, change(m,k)) + 3)
    print(str(m[k]))
    m.set(k, m.get_or(k, change(m,k)) / 0)
}
""", "change\n9 40\nchange\n43\nchange\n", "error: division by zero\n"

    yield "collision", """
fn check(rd_map_update: str) -> void {
    let m: {i64: i64} = {}
    let k: i64 = 1
    m.set(k, m.get_or(k, 8) - 2)
    print("{rd_map_update} {m[k]}")
}
fn main() -> void {
    check("shadowed")
    let rd_map_update_x: str = "ok"
    let m: {i64: i64} = {}
    let k: i64 = 1
    m.set(k, m.get_or(k, 8) - 2)
    print("{rd_map_update_x} {m[k]}")
}
""", "shadowed 6\nok 6\n", ""

    yield "fallback", """
fn main() -> void {
    let m: {i64: i64} = {}
    let k: i64 = 1
    m.set(k, m.get_or(k, 7) + (2))
    m.set(k, m.get_or(k, 5) + -1)
    m.set(k, m.get_or(k, 0) + 1 + 2)
    print(str(m[k]))
    m.set(k, m.get_or(k, 0) + 9223372036854775807)
}
""", "11\n", "error: integer overflow\n"


def verify(probe, src, generated):
    # These fixtures have one set per line. Supply the known caller context
    # for the parameter and local shadow cases. No scopes are inferred by C.
    operators = {"+": "add", "-": "sub", "*": "mul", "/": "div", "%": "rem",
                 "==": "eq", "!=": "ne", "<": "lt", "<=": "le", ">": "gt", ">=": "ge"}
    predicted = []
    shadowed = False
    for line in map(str.strip, src.splitlines()):
        if line.startswith("fn "):
            shadowed = "(rd_map_update:" in line
        if line.startswith("let rd_map_update:"):
            shadowed = True
        if ".set(" in line:
            op = subprocess.check_output([probe, line, "shadowed" if shadowed else "clear"],
                                         text=True, timeout=10)
            predicted.append("fallback" if op == "fallback" else operators[op])
    observed = []
    for line in generated.splitlines():
        if "rd_map_update(" in line:
            observed.append(re.search(r", rd_(\w+)\)", line).group(1))
        elif "rd_map_set(" in line:
            observed.append("fallback")
    assert predicted and predicted == observed, (predicted, observed, generated)
    assert generated.count("rd_env_get_or(") == src.count("env.get_or(")
    assert generated.count("rd_map_get_or(") == src.count(".get_or(") - src.count(
        "env.get_or(") - generated.count("rd_map_update(")
    return len(predicted), predicted.count("fallback")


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
    calls = fallbacks = 0
    for i, (name, src, output, error) in enumerate(fixtures(), start=1):
        path = tmp / f"{name}.rodeo"
        path.write_text(src, encoding="utf-8")
        binary, captured = tmp / name, tmp / f"{name}.c"
        result = subprocess.run([rodeo, "brand", path, "-o", binary], capture_output=True,
                                env=dict(env, CAPTURE=str(captured)), timeout=60)
        assert result.returncode == 0, (name, result.stderr)
        count, ordinary = verify(probe, src, captured.read_text(encoding="utf-8"))
        calls += count
        fallbacks += ordinary
        result = subprocess.run([binary], capture_output=True, timeout=10)
        assert (result.returncode, result.stdout, result.stderr) == (
            int(bool(error)), output.encode(), error.encode()), (name, result)
    print(f"{calls - fallbacks} fused, {fallbacks} fallback, {i} executable results matched")


if __name__ == "__main__":
    with TemporaryDirectory() as directory:
        run(sys.argv[1], sys.argv[2], Path(directory))
