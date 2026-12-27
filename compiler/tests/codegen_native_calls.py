"""Replace only scalar fragments inside frozen wrappers, then execute both."""

import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory

from codegen_native_parity import LOW, OVERFLOW, ZERO, reference


SOURCE = """\
struct Point { label: str x: i64 y: f64 b: bool }
struct Row { point: Point }
fn left(x: i64) -> i64 {
    print("L")
    return x
}
fn right(x: i64) -> i64 {
    print("R")
    return x
}
fn add(x: i64, y: i64) -> i64 { return x + y }
fn negate(x: bool) -> bool { return !x }
fn half(x: f64) -> f64 { return x / 2.0 }
fn zero() -> i64 { return 0 }
fn parse(s: str) -> !i64 { return i64.parse(s) }
fn length(s: str) -> i64 { return s.len() }
fn probe_nested(x: i64) -> i64 { return add(zero(), add(x, 1)) }
fn probe_pair(x: i64) -> i64 { return add(left(x), right(x)) }
fn probe_order(x: i64) -> i64 { return add(left(x) + 1, right(x) + 2) }
fn probe_first(x: i64) -> i64 { return add(left(x) + 1, right(x) / x) }
fn probe_neg(x: i64) -> i64 { return -(left(x)) }
fn probe_div(x: i64, y: i64) -> i64 { return left(x) / (right(y)) }
fn probe_rem(x: i64, y: i64) -> i64 { return (left(x)) % right(y) }
fn probe_float(x: f64) -> f64 { return half(half(x) + 1.0) }
fn probe_flag(x: i64) -> bool { return negate(x == zero()) }
fn probe_point(p: Point) -> i64 {
    let v: i64 = add(p.x, 1)
    return v
}
fn probe_row(row: Row) -> f64 {
    let v: f64 = half(row.point.y)
    return v
}
fn probe_bool(p: Point) -> bool {
    let v: bool = p.b
    return v
}
fn probe_index(xs: [i64]) -> i64 {
    let v: i64 = xs[right(0)]
    return v
}
fn probe_argument() -> i64 { return left(length("abc")) }
fn probe_boxed() -> i64 { return length("abc") }
fn probe_result() -> !i64 { return parse("12") }
fn probe_lazy() -> bool { return false && left(1) == 0 }
fn main() -> !void {
    let args: [str] = env.args()
    let p: Point = Point { label: "p", x: 41, y: 3.0, b: true }
    let row: Row = Row { point: p }
    let xs: [i64] = [42]
"""

# Optional stdout before an error checks that later arguments were skipped.
CASES = [
    ("nested(41)", "42"), ("pair(5)", ("L\nR\n10", "R\nL\n10")),
    ("order(5)", "L\nR\n13"), ("first(9223372036854775807)", "L", OVERFLOW),
    ("first(0)", "L", ZERO), ("neg(3)", "L\n-3"),
    ("div(7, 2)", "R\nL\nR\n3"), ("rem(7, 2)", "R\nL\nR\n1"),
    ("div(1, 0)", "R", ZERO), ("rem(1, 0)", "R", ZERO),
    ("float(4.0)", "1.5"), ("flag(0)", "false"),
    ("point(p)", "42"), ("row(row)", "1.5"), ("bool(p)", "true"),
    ("index(xs)", "R\n42"), ("argument()", "L\n3"), ("boxed()", "3"),
    ("result()?", "12"), ("lazy()", "false"),
]
# Do not execute undefined operations in the reference.
CHECKED = [(f"neg({LOW})", "L", OVERFLOW), (f"div({LOW}, -1)", "R\nL\nR", OVERFLOW),
           (f"rem({LOW}, -1)", "R\nL\nR", OVERFLOW)]
BOXED = {"index": "rd_list_get_i64(xs, rd_impl_right(0))", "argument": "rd_impl_left(rd_fn_length(",
         "boxed": "rd_fn_length(", "result": "rd_fn_parse(", "lazy": "RdVal _sc"}


def normalize(body):
    """The probe resets its counter between functions."""
    ids = {}
    return re.sub(r"_n\d+\b", lambda m: ids.setdefault(m[0], f"_n{len(ids) + 1}"), body)


def without_guards(body):
    """Undo only the added overflow checks and inline-call captures."""
    saved, lines = {}, []
    for line in body.splitlines(keepends=True):
        capture = re.fullmatch(r"    int64_t (_n\d+) = (rd_impl_\w+\(_nv_[xy]\));\n", line)
        if capture:
            saved[capture[1]] = capture[2]
            continue
        if re.fullmatch(r'    if \(\(_n\d+\) == INT64_MIN(?: && \(\w+\) == -1)?\) '
                        r'rd_abort\("integer overflow"\);\n', line):
            continue
        zero = re.fullmatch(r'    if \(\((_n\d+)\) == 0\) rd_abort\("division by zero"\);\n', line)
        if zero and zero[1] in saved:
            continue
        lines.append(re.sub(r"_n\d+\b", lambda m: saved.get(m[0], m[0]), line))
    return "".join(lines)


def compare(src, frozen, probe):
    records = subprocess.check_output([probe, src, "calls"], text=True, timeout=20).split("@")[1:]
    assert len(records) == src.count("fn probe_")
    generated = frozen
    for record in records:
        header, new = record.split("\n", 1)
        name, mode = header.removeprefix("probe_").split()
        match = re.search(rf"rd_(?:fn|impl)_probe_{name}\([^\n]*\) \{{\n(.*?)\n\}}",
                          generated, flags=re.S)
        assert match, name
        body = match[1] + "\n"
        if name in BOXED:
            assert mode == "boxed" and not new and BOXED[name] in body, (name, mode, body)
            continue
        assert mode == "native"
        # The probe starts fresh for each expression. Drop the function's
        # parameter copies and normalize just the starting temporary number.
        old = re.sub(r"^(    \w+ _nv_[xy] = [xy];\n)+", "", body)
        old = old.split('    rd_abort("missing return");')[0]
        if "_nv_v =" in old:
            old = old.split("    return rd_")[0]
        expected = new
        if name in ("neg", "div", "rem", "first"):
            assert new.count("INT64_MIN") == 1
            if name in ("div", "rem"):
                assert new.count("division by zero") == 2
            expected = without_guards(new)
        assert normalize(old) == normalize(expected), (name, old, new)
        assert old and old in body
        start, end = match.span(1)
        generated = generated[:start] + body.replace(old, new, 1) + generated[end + 1:]
    print(len(records) - len(BOXED), "native fragments including 4 checked operations,",
          len(BOXED), "boxed selections")
    return generated


def run(tmp, probe, rodeo):
    cc = os.getenv("CC", "cc")
    cases = CASES + CHECKED
    src = SOURCE + "".join(f'    if args[0] == "{i}" {{ print(str(probe_{case[0]})) }}\n'
                           for i, case in enumerate(cases)) + "}\n"
    ref, frozen = reference(tmp, rodeo, cc, src)
    code = compare(src, frozen, probe)
    path, obj, exe = tmp / "calls.c", tmp / "calls.o", tmp / "calls"
    path.write_text(code, encoding="utf-8")
    runtime = Path("crates/rodeo/runtime")
    flags = ["-std=c11", "-O3", "-pthread", "-I", runtime]
    if os.getenv("SANITIZE") == "1":
        flags += ["-O1", "-g", "-fno-omit-frame-pointer", "-fsanitize=address,undefined",
                  "-fno-sanitize-recover=all"]
    subprocess.run([cc, *flags, "-Wall", "-Wextra", "-Werror", "-Wpedantic",
                    "-Wconversion", "-Wshadow", "-c", path, "-o", obj], check=True)
    subprocess.run([cc, *flags, obj, runtime / "rodeo_rt.c", "-lm", "-o", exe], check=True)
    for i, (call, out, *err) in enumerate(cases):
        outputs = (out,) if isinstance(out, str) else out
        expected = [(int(bool(err)), (o + "\n").encode(),
                     (err[0] + "\n").encode() if err else b"") for o in outputs]
        for prog in ([ref, exe] if i < len(CASES) else [exe]):
            r = subprocess.run([prog, str(i)], capture_output=True, timeout=20)
            result = (r.returncode, r.stdout, r.stderr)
            assert result in expected, (call, prog, result, expected)
            expected = [result]
    print(len(CASES), "reference executions matched and", len(CHECKED), "overflow checks passed")


if __name__ == "__main__":
    with TemporaryDirectory() as directory:
        run(Path(directory), sys.argv[1], sys.argv[2])
