"""Compare the C ABI probe with frozen Rodeo declarations, wrappers and runs."""

import json
import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory


def matrix():
    params = ["", "v: i64", "v: bool", "v: f64", "i: i64, f: f64, b: bool",
              "v: str, i: i64", "v: Duration", "v: [i64]", "v: [!i64]", "v: !i64",
              "v: !bool", "v: !f64", "v: {str: i64}"]
    results = [("i64", "1"), ("bool", "true"), ("f64", "1.5"), ("void", ""),
               ("str", '"key"'), ("Duration", "1ms"), ("!i64", "1"), ("!f64", "1.5"),
               ("!bool", "true"), ("!void", "")]
    src = ""
    for i, args in enumerate(params):
        for j, (ret, value) in enumerate(results):
            body = "return " + value if value else ""
            src += f"fn test_{i}_{j}({args}) -> {ret} {{ {body} }}\n"
    return src + """
fn main() -> !void {
    test_0_3()
    test_0_9()?
    print(str(test_4_2(10, 2.0, false)))
    print(str(test_5_0("hey", 2)))
    print(str(test_1_8(9)?))
}
"""


def programs():
    yield "matrix", matrix(), "1.5\n1\ntrue\n"
    # The #97 regressions exercise Ok/Err in locals, parameters and lists.
    for file, expected in [
        ("result_values", ["7\n9\ninvalid i64\n1.5\ntrue\n", "12\ninvalid i64\ninvalid i64\n-3\n"]),
        ("implicit_ok", ["hi\n150.25\n7\n3\nm\n9\nhi\nok\ndone\n", "7\n-9\ninvalid i64\nitem:42\nlast\n"]),
    ]:
        source = Path(f"crates/rodeo/tests/{file}.rs").read_text(encoding="utf-8")
        fixtures = re.findall(r'r#"(.*?)"#', source, re.S)
        assert len(fixtures) == len(expected)
        for i, src in enumerate(fixtures):
            yield f"{file}{i}", src, expected[i]
    yield "list", """
fn plus(x: i64) -> i64 { return x + 1 }
fn main() -> void {
    let x: i64 = 2
    let xs: [i64] = [1, ((x))]
    let ys: [i64] = [x + 1, -1]
    let zs: [i64] = task.map(xs, plus)
    print("{xs[0]} {ys[1]} {zs[1]}")
}
""", "1 -1 3\n"
    yield "propagation", """
fn bad() -> !i64 { return i64.parse("bad") }
fn main() -> !void { print(str(bad()?)) }
""", ""


def verify(probe, src, emitted, snapshot=False):
    args = [probe, src] + (["snapshot"] if snapshot else [])
    records = subprocess.check_output(args, text=True, timeout=30)
    functions = native = 0
    lines = emitted.splitlines()
    for line in records.splitlines():
        tag, name, kind, *remaining = line.split()
        if tag == "local":
            var = name if kind == "RdVal" else "_nv_" + name
            assert f"    {kind} {var} = " in body, (line, body)
            continue
        functions += 1
        voidish, result, *params = remaining
        fields = list(zip(params[::3], params[1::3], params[2::3]))
        boxed_args = ", ".join(f"RdVal {n}" for n, _, _ in fields) or "void"
        boxed = f"RdVal rd_fn_{name}({boxed_args})"
        assert boxed + ";" in lines and boxed + " {" in lines, line
        body = emitted.split(boxed + " {\n")[1].split("\n}\n")[0]
        if kind == "RdVal":
            assert f"rd_impl_{name}(" not in emitted, line
            if voidish == "1":
                end = "rd_ok(rd_void())" if result == "1" else "rd_void()"
                assert body.endswith(f"return {end};"), (line, body)
            for n, ty, field in fields:
                if field != "-":
                    assert f"    {ty} _nv_{n} = {n}.{field};" in body, (line, body)
            continue
        native += 1
        assert name != "main" and result == "0" and all(f != "-" for _, _, f in fields)
        types = ", ".join(f"{ty} {n}" for n, ty, _ in fields) or "void"
        impl = f"static {kind} rd_impl_{name}({types})"
        assert impl + ";" in lines and impl + " {" in lines, line
        call_args = ", ".join(f"{n}.{field}" for n, _, field in fields)
        call = f"rd_impl_{name}({call_args})"
        if kind == "void":
            assert body == f"    {call};\n    return rd_void();", (line, body)
        else:
            box = {"int64_t": "rd_i64", "double": "rd_f64", "int": "rd_bool"}[kind]
            assert body == f"    return {box}({call});", (line, body)
        body = emitted.split(impl + " {\n")[1].split("\n}\n")[0]
    return functions, native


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
    total = native = 0
    for i, (name, src, expected) in enumerate(programs(), start=1):
        path = tmp / f"{name}.rodeo"
        path.write_text(src, encoding="utf-8")
        binary, captured = tmp / name, tmp / f"{name}.c"
        result = subprocess.run([rodeo, "brand", path, "-o", binary], capture_output=True,
                                env=dict(env, CAPTURE=str(captured)), timeout=60)
        assert result.returncode == 0, (name, result.stderr)
        emitted = captured.read_text(encoding="utf-8")
        count, impls = verify(probe, src, emitted)
        total += count
        native += impls
        if name == "list":
            assert emitted.count("rd_list_new_i64()") == 1 and "rd_list_new()" in emitted
        result = subprocess.run([binary], capture_output=True, timeout=10)
        error = b"error: invalid i64\n" if name == "propagation" else b""
        assert (result.returncode, result.stdout, result.stderr) == (
            int(bool(error)), expected.encode(), error), (name, result)

    # REPL snapshots disable unboxing of locals while helper ABIs stay native.
    helper = "fn plus(x: i64) -> i64 { return x + 1 }"
    binding = "let num: i64 = plus(1)"
    captured = tmp / "snapshot.c"
    result = subprocess.run([rodeo, "repl", "--json"], input=f"{helper}\n{binding}\n".encode(),
                            capture_output=True, env=dict(env, CAPTURE=str(captured)), timeout=60)
    assert result.returncode == 0 and not result.stderr, result
    records = [json.loads(line) for line in result.stdout.splitlines()]
    assert len(records) == 2 and all(r["ok"] for r in records), records
    src = f"{helper}\nfn main() -> !void {{ {binding} }}"
    emitted = captured.read_text(encoding="utf-8")
    count, impls = verify(probe, src, emitted, snapshot=True)
    assert "__repl_vals[] = {num}" in emitted
    print(f"{total + count} signatures including {native + impls} native wrappers, "
          f"{i} executable results and a REPL snapshot matched")


if __name__ == "__main__":
    with TemporaryDirectory() as directory:
        run(sys.argv[1], sys.argv[2], Path(directory))
