"""Compare native return expressions and runtime behavior with a frozen Unix CLI."""

import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory


OVERFLOW = "error: integer overflow"
ZERO = "error: division by zero"
HIGH = "9223372036854775807"
LOW = "(-9223372036854775807 - 1)"
TYPES = {"i64": "int64_t", "f64": "double", "bool": "int"}

# The frozen binary has undefined behavior for these three operations.
# Only the new runner receives these inputs, using volatile operands.
CHECKED_ONLY = [
    ("neg_plus", "i64", "low, 0", OVERFLOW),
    ("quot", "i64", "low, minus_one", OVERFLOW),
    ("rem", "i64", "low, minus_one", OVERFLOW),
]


def fixtures():
    # Name, parameter type (x and y), result, expression, inputs and expected lines.
    yield "add", "i64", "i64", "x + y", [
        ("40, 2", "42"), (f"{HIGH}, 1", OVERFLOW), (f"{LOW}, -1", OVERFLOW)]
    yield "sub", "i64", "i64", "x - y", [
        ("3, 5", "-2"), (f"{LOW}, 1", OVERFLOW), (f"{HIGH}, -1", OVERFLOW)]
    yield "mul", "i64", "i64", "x * y", [
        ("-3, 7", "-21"), (f"{HIGH}, 2", OVERFLOW), (f"{LOW}, -1", OVERFLOW)]
    yield "quot", "i64", "i64", "x / y", [
        ("-7, 2", "-3"), (f"{LOW}, 2", "-4611686018427387904"), ("1, 0", ZERO),
        (f"{LOW}, 0", ZERO), (f"{LOW}, 1", "-" + str(1 << 63)), (f"-{HIGH}, -1", HIGH)]
    yield "rem", "i64", "i64", "x % y", [
        ("-7, 2", "-1"), ("1, 0", ZERO), (f"{LOW}, 0", ZERO), (f"{LOW}, 1", "0"),
        (f"-{HIGH}, -1", "0")]
    yield "neg_plus", "i64", "i64", "-x + y", [
        (f"-{HIGH}, 0", HIGH), (f"{HIGH}, 0", "-" + HIGH), ("0, 0", "0")]
    yield "mix", "i64", "i64", "-((x + 2) * y) / (x - y)", [("4, 2", "-6")]
    yield "first", "i64", "i64", "(x + 1) + (x / y)", [(f"{HIGH}, 0", OVERFLOW)]
    yield "second", "i64", "i64", "(x / y) + (x + 1)", [(f"{HIGH}, 0", ZERO)]
    yield "last", None, "i64", LOW, [("", "-9223372036854775808")]
    yield "sign", "f64", "f64", "-(x + 2.0) * (x - y) / y", [("4.0, 2.0", "-6")]
    yield "fdiv", "f64", "f64", "x / y", [("3.5, 2.0", "1.75"), ("1.0, 0.0", "inf")]
    yield "invert", "bool", "bool", "!(x == !y)", [("true, false", "false"), ("true, true", "true")]
    yield "unequal", "bool", "bool", "x != y", [("false, true", "true")]
    yield "comp", "i64", "bool", "((x + 1) >= (y - 2))", [("2, 5", "true")]
    for i, (op, result) in enumerate([("==", "false"), ("!=", "true"), ("<", "true"),
                                       ("<=", "true"), (">", "false"), (">=", "false")]):
        for ty, args in [("i64", "5, 9"), ("f64", "1.5, 2.0")]:
            yield f"cmp_{ty}_{i}", ty, "bool", f"x {op} y", [(args, result)]
    for i, (literal, result) in enumerate([
        ("-0.0", "-0"), ("0.00001", "1e-05"), ("0.0001", "0.0001"),
        ("1.0000000000000002", "1"), ("10000000000000000.0", "1e+16"),
        ("0." + "0" * 323 + "5", "4.94065645841247e-324"),
    ]):
        yield f"float_{i}", None, "f64", literal, [("", result)]
    # Keep fallback functions last. Their boxed RHS can have a different
    # number of temporaries from the frozen emitter's nested native path.
    yield "skip_and", None, "bool", "false && 1 / (1 - 1) == 0", [("", "false")]
    yield "skip_or", None, "bool", "true || 1 % (1 - 1) == 0", [("", "true")]
    yield "take_and", None, "bool", "true && 1 / (1 - 1) == 0", [("", ZERO)]
    yield "take_or", None, "bool", "false || 1 % (1 - 1) == 0", [("", ZERO)]
    yield "frem", None, "f64", "3.0 % 2.0", [("", "error: % needs i64 operands")]


def program():
    helpers, cases = [], []
    for name, ty, ret, expr, inputs in fixtures():
        args = f"x: {ty}, y: {ty}" if ty else ""
        helpers.append(f"fn {name}({args}) -> {ret} {{ return {expr} }}")
        cases.extend((name, ret, args, expected) for args, expected in inputs)
    main = ["fn main() -> void {", "    let args: [str] = env.args()"]
    for i, (name, _, args, _) in enumerate(cases):
        main.append(f'    if args[0] == "{i}" {{ print(str({name}({args}))) }}')
    return "\n".join(helpers + main + ["}", ""]), cases


def reference(tmp, rodeo, cc, src):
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
    path, binary, captured = tmp / "test.rodeo", tmp / "ref", tmp / "ref.c"
    path.write_text(src, encoding="utf-8")
    env = dict(os.environ, CC=str(wrapper), REAL_CC=cc, CAPTURE=str(captured),
               RODEO_CACHE=str(tmp / "cache"))
    subprocess.run([rodeo, "brand", path, "-o", binary], env=env, check=True,
                   timeout=90, stdout=subprocess.DEVNULL)
    return binary, captured.read_text(encoding="utf-8")


def guarded_reference(body):
    """Permit exactly one extra guard before each unsafe integer operation."""
    lines = []
    for line in body.splitlines(keepends=True):
        neg = re.fullmatch(r"    int64_t _n\d+ = -\((\w+)\);\n", line)
        div = re.fullmatch(r"    int64_t _n\d+ = \((\w+)\) [/%] \((\w+)\);\n", line)
        if neg:
            lines.append(f'    if (({neg[1]}) == INT64_MIN) rd_abort("integer overflow");\n')
        if div:
            lines.append(f'    if (({div[1]}) == INT64_MIN && ({div[2]}) == -1) '
                         'rd_abort("integer overflow");\n')
        lines.append(line)
    return "".join(lines)


def candidate(tmp, probe, cc, src, cases, frozen):
    records = subprocess.check_output([probe, src], text=True, timeout=30).split("@")[1:]
    assert len(records) == len(list(fixtures()))
    generated = '#include "rodeo_rt.h"\n'
    native = 0
    for record, (name, ty, ret, expr, _) in zip(records, fixtures()):
        header, code = record.split("\n", 1)
        args = f"{TYPES[ty]} x, {TYPES[ty]} y" if ty else "void"
        signature = f"static {TYPES[ret]} rd_impl_{name}({args}) {{\n"
        body = frozen.split(signature)[1].split('    rd_abort("missing return");')[0]
        if ty:
            for param in "xy":
                prefix = f"    {TYPES[ty]} _nv_{param} = {param};\n"
                assert body.startswith(prefix)
                body = body[len(prefix):]
        if "&&" in expr or "||" in expr:
            assert header == name + " boxed" and "RdVal _sc" in body and "RdVal _sc" in code
        elif name == "frem":
            assert header == name + " boxed" and "rd_rem(" in body and "rd_rem(" in code
        else:
            assert header == name + " native" and guarded_reference(body) == code, (name, body, code)
            native += 1
        params = f"{TYPES[ty]} _nv_x, {TYPES[ty]} _nv_y" if ty else "void"
        generated += f"static {TYPES[ret]} test_{name}({params}) {{\n{code}}}\n"
    print(f"{native} native fragments matched with guards, {len(records) - native} fallbacks selected")
    generated += "int main(int argc, char **argv) {\n    rd_init(argc, argv);\n"
    generated += "    volatile int64_t low = INT64_MIN, minus_one = -1;\n"
    generated += "    if (argc != 2) return 2;\n    switch (atoi(argv[1])) {\n"
    for i, (name, ty, args, _) in enumerate(cases):
        generated += f"    case {i}: rd_print(rd_{ty}(test_{name}({args}))); break;\n"
    generated += "    default: return 2;\n    }\n    return 0;\n}\n"

    runner, binary, obj = tmp / "runner.c", tmp / "runner", tmp / "runner.o"
    runner.write_text(generated, encoding="utf-8")
    runtime = Path("crates/rodeo/runtime")
    flags = ["-std=c11", "-O3", "-pthread", "-I", runtime]
    if os.getenv("SANITIZE") == "1":
        flags += ["-O1", "-g", "-fno-omit-frame-pointer", "-fsanitize=address,undefined",
                  "-fno-sanitize-recover=all"]
    subprocess.run([cc, *flags, "-Wall", "-Wextra", "-Werror", "-Wpedantic", "-Wconversion",
                    "-Wshadow", "-c", runner, "-o", obj], check=True)
    subprocess.run([cc, *flags, obj, runtime / "rodeo_rt.c", "-lm", "-o", binary], check=True)
    return binary


def run(tmp, probe, rodeo):
    cc = os.getenv("CC", "cc")
    src, cases = program()
    ref, frozen = reference(tmp, rodeo, cc, src)
    binary = candidate(tmp, probe, cc, src, cases + CHECKED_ONLY, frozen)
    errors = 0
    for i, (name, _, args, expected) in enumerate(cases):
        failure = expected.startswith("error:")
        errors += failure
        line = (expected + "\n").encode()
        output = (1, b"", line) if failure else (0, line, b"")
        for exe in ref, binary:
            r = subprocess.run([exe, str(i)], capture_output=True, timeout=20)
            assert (r.returncode, r.stdout, r.stderr) == output, (exe, name, args, expected, r)
    print(f"{len(cases) - errors} outputs and {errors} runtime failures matched")
    for i, (name, _, _, expected) in enumerate(CHECKED_ONLY, start=len(cases)):
        r = subprocess.run([binary, str(i)], capture_output=True, timeout=20)
        assert (r.returncode, r.stdout, r.stderr) == (1, b"", (expected + "\n").encode()), (name, r)
    print("INT64_MIN negation, division and remainder aborted with integer overflow")


if __name__ == "__main__":
    with TemporaryDirectory() as directory:
        run(Path(directory), sys.argv[1], sys.argv[2])
