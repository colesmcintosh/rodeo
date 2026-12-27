"""Check ordered sort helper choices and executable behavior against frozen Rodeo."""

import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory


def fixtures():
    # Reuse the exact sort integration programs during the Rust migration.
    tests = Path("crates/rodeo/tests/stdlib_sort.rs").read_text(encoding="utf-8")
    for name, choices, output, error in [
        ("cached_keys_preserve_aliases_ties_and_borrowed_strings", "CCC", "borrowed\nc\na\nd\n", ""),
        ("sort_by_keeps_effectful_interpolation_calls_in_order", "F", "2\n3\n1\n3\n2\n123\n", ""),
        ("sort_by_preserves_first_error_and_skips_short_lists", "CCC", "", "error: integer overflow\n"),
        ("sort_by_rejects_unsafe_cache_candidates", "FFF", "5\n", ""),
        ("sort_by_falls_back_when_bindings_shadow_cached_helper", "FFFF", "loop 4\nlocal 2\nparam 1\n3\n", ""),
    ]:
        match = re.search(r'fn ' + name + r'\(\)\s*\{\s*let src = r#"(.*?)"#;', tests, re.S)
        assert match, name
        yield name, match[1], choices, output, error

    # Both equal-key groups and the input alias must preserve original order.
    for name, ret, expr, choices, expected in [
        ("parity", "i64", "x % 2", "C", "2431"),
        ("bool", "bool", "x > 2", "C", "2134"),
        ("duration", "Duration", "1s", "C", "3241"),
        ("literal", "str", '"key"', "C", "3241"),
        ("prefix", "str", '"p{x % 2}!"', "C", "2431"),
        ("single", "str", '"{x}"', "C", "1234"),
        ("borrowed", "str", '"{x}!"', "F", "1234"),
        ("group", "str", '"{(x % 2)}!"', "F", "2431"),
        ("call", "str", "str(x)", "F", "1234"),
        ("index", "i64", "[x][0]", "F", "1234"),
    ]:
        src = f"fn key(x: i64) -> {ret} {{ return {expr} }}\n" + """
fn main() -> void {
    let xs: [i64] = [3, 2, 4, 1]
    let alias: [i64] = xs
    xs.sort_by(key)
    print("{alias[0]}{alias[1]}{alias[2]}{alias[3]}")
}
"""
        yield name, src, choices, expected + "\n", ""

    yield "shadow_order", """
fn key(x: i64) -> i64 { return x }
fn earlier() -> void {
    let xs: [i64] = [3, 2]
    xs.sort_by(key)
    if false {
        var rd_list_sort_by_cached: str = "local"
        xs.sort_by(key)
    }
    xs.sort_by(key)
    print(str(xs[0]))
}
fn main() -> void {
    earlier()
    let xs: [i64] = [2, 1]
    let rd_list_sort_by_cached_x: str = "near"
    xs.sort_by(key)
    print(str(xs[0]))
}
""", "CFFC", "2\n1\n", ""

    # Function symbols are prefixed in generated C. Only binding names shadow.
    yield "function_name", """
fn rd_list_sort_by_cached(x: i64) -> i64 { return x }
fn main() -> void {
    let xs: [i64] = [2, 1]
    xs.sort_by(rd_list_sort_by_cached)
    print(str(xs[0]))
}
""", "C", "1\n", ""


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
    calls = 0
    for i, (name, src, choices, output, error) in enumerate(fixtures(), start=1):
        path = tmp / f"{i}.rodeo"
        path.write_text(src, encoding="utf-8")
        binary, captured = tmp / f"prog{i}", tmp / f"{i}.c"
        result = subprocess.run([rodeo, "brand", path, "-o", binary], capture_output=True,
                                env=dict(env, CAPTURE=str(captured)), timeout=60)
        assert result.returncode == 0, (name, result.stderr)
        emitted = "".join("C" if cached else "F" for cached in
                          re.findall(rb"\brd_list_sort_by(_cached)?\(", captured.read_bytes()))
        predicted = subprocess.check_output([probe, src], text=True, timeout=10)
        assert predicted == emitted == choices, (name, predicted, emitted, choices)
        result = subprocess.run([binary], capture_output=True, timeout=10)
        assert (result.returncode, result.stdout, result.stderr) == (
            int(bool(error)), output.encode(), error.encode()), (name, result)
        calls += len(choices)
    print(f"{calls} sort helper choices and {i} executable results matched")


if __name__ == "__main__":
    with TemporaryDirectory() as directory:
        run(sys.argv[1], sys.argv[2], Path(directory))
