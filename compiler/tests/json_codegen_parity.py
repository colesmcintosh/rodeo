"""Compare C11 JSON helpers and real runtime results with a frozen Unix CLI."""

import json
import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory


DECLS = """
struct Repo { name: str, stargazers_count: i64 }
struct Bundle { repos: [Repo], byName: {str: Repo}, ok: bool, score: f64 }
struct Empty {}
struct Record { id: i64, category: str, region: str, score: f64, active: bool }
enum Choice { A, B }
struct Flags { flag: Choice, values: [!bool], error: Error }
struct Example { name: str, stars: i64 }
"""
ROOTS = [
    "Bundle", "[Repo]", "Repo", "{str: Repo}", "[{str: [Repo]}]", "Empty",
    "str", "i64", "f64", "bool", "Error", "fs.Entry", "proc.Output", "http.Response",
    "!i64", "[!i64]", "[i64]", "{str: !bool}", "{i64: bool}", "Duration", "Choice",
    "Bundle", "Flags", "Example", "[Record]",
]

# Standalone harness for generated helpers. Every wrapper is referenced,
# including parsers requested only by another type.
RUNNER = """
int main(int argc, char **argv) {
    rd_init(argc, argv);
    if (argc != 3) return 2;
    size_t i = (size_t)strtoul(argv[1], NULL, 10);
    if (i >= sizeof roots / sizeof roots[0]) return 2;
    RdVal file = rd_fs_read(rd_str_lit(argv[2], (int64_t)strlen(argv[2])));
    if (file.tag == RD_ERR) return rd_main_status(file);
    RdVal value = roots[i](rd_ok_value(file));
    if (value.tag == RD_ERR) return rd_main_status(value);
    RdVal v = rd_ok_value(value);
    if (i + 1 == sizeof roots / sizeof roots[0]) printf("%lld\\n", (long long)v.as.list->len);
    else rd_print(rd_json_stringify(v));
    return 0;
}
"""


def fixtures():
    repo = {"name": "π", "stargazers_count": 3}
    bundle = {"repos": [repo], "byName": {"a": repo}, "ok": True, "score": 2.5}
    valid = [
        bundle, [repo, dict(repo, ignored=[1, {"n": None}])], repo, {"a": repo},
        [{"group": [repo]}], {"ignored": {"key": None}}, 'café "hello"\nthere', -42,
        1.25, False, {"msg": "failed", "code": "E"},
        {"path": "file", "is_file": True, "is_dir": False, "size": 9},
        {"stdout": "ok", "stderr": "", "status": 0},
        {"status": 200, "body": "abc", "ok": True},
        7, [1, 2], [], {"key": True}, {"key": False}, 12, "A", bundle,
        {"flag": "A", "values": [True], "error": {"msg": "failed", "code": "E"}},
        {"name": "rodeo", "stars": 42}, [],
    ]
    assert len(valid) == len(ROOTS)
    for i, data in enumerate(valid):
        yield i, json.dumps(data, ensure_ascii=False).encode(), True
    yield 1, Path("crates/rodeo/tests/fixtures/github_repos.json").read_bytes(), True
    yield 2, br'{"na\u006de":"first","name":"last","stargazers_count":4}', True
    yield 3, b'{}', True
    yield 5, b'{}', True
    yield 17, b'{"a":true,"a":false}', True
    yield 20, b'null', True
    yield 23, Path("examples/repo.json").read_bytes(), True
    for i, errors in [
        (0, ['{}', '{"repos":[],"byName":{"outer":{"name":"A","stargazers_count":null}}}']),
        (1, ['[{}]', '[null]', '[{"name":1}]', '[{"name":"ok","stargazers_count":3} false]']),
        (2, ['{"name":"x"}', '{"name":"x","stargazers_count":"many"}',
             '{"name":null}', '{"ignored":[}', '{"name" "missing colon"}', '{"name":"a",}']),
        (3, ['{"x":42}', '{"x":{"name":false}}', '{"x" null}']),
        (4, ['[{"k":[{"name":"one","stargazers_count":0},{"name":null}]}]']),
        (5, ['null', '{"x":1', '{"x":false} extra']),
        (6, ['null', '123', '"unterminated']),
        (7, ['null', 'true', '1 2', '2.5']),
        (8, ['false', '"nan"']), (9, ['null', '1']),
        (10, ['{"msg":"oops"}']), (11, ['{}']), (12, ['null']), (13, ['{}']),
        (14, ['"bad"']), (15, ['[1,null]']), (16, ['[1,]']),
        (17, ['{"k":null}', '{"k":true']), (18, ['null']),
        (22, ['{"flag":null}', '{"flag":"A","values":[true, null]}',
              '{"flag":"A","values":[],"error":{"code":"E"}}']),
        (23, ['{"name":"rodeo","stars":"many"}', '{"name":"rodeo"}']),
    ]:
        for bad in errors:
            yield i, bad.encode(), False
    # Exercise the full 50k record size without stringifying the entire list.
    rows = [f'{{"id":{i},"category":"cat_{i % 20}","region":"north","score":1.25,'
            '"active":true,"extra":null}' for i in range(50000)]
    yield len(ROOTS) - 1, ("[" + ",".join(rows) + "]").encode(), True


def reference(tmp, rodeo, cc):
    capture, binary = tmp / "ref.c", tmp / "ref"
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
    src = DECLS + """
fn main() -> !void {
    let args: [str] = env.args()
    let input: str = fs.read(args[1])?
"""
    for i, ty in enumerate(ROOTS):
        output = f"str(v{i}.len())" if i == len(ROOTS) - 1 else f"json.stringify(v{i})"
        src += f'    if args[0] == "{i}" {{\n        let v{i}: {ty} = json.parse<{ty}>(input)?\n'
        src += f"        print({output})\n    }}\n"
    path = tmp / "test.rodeo"
    path.write_text(src + "}\n", encoding="utf-8")
    env = dict(os.environ, CC=str(wrapper), REAL_CC=cc, CAPTURE=str(capture),
               RODEO_CACHE=str(tmp / "cache"))
    subprocess.run([rodeo, "brand", path, "-o", binary], env=env, check=True,
                   timeout=90, stdout=subprocess.DEVNULL)
    return binary, path.read_bytes(), capture.read_bytes()


def candidate(tmp, probe, cc, program, src):
    probe_out = subprocess.check_output([probe, program], timeout=30)
    names, size, payload = probe_out.split(b"\n", 2)
    protos, defs = payload[:int(size)], payload[int(size):]
    body = src.index(b"RdVal rd_fn_main(void) {")
    assert src[src.index(b"static RdVal rd_jp_"):body] == protos
    assert src[src.index(b"static RdVal rd_jpi_", body):src.index(b"int main(")] == defs
    assert re.findall(rb"(rd_jp_\d+)\(input\)", src) == names.split()
    assert len(names.split()) == len(ROOTS)
    header = b'#include "rodeo_rt.h"\n\n' + protos + defs
    # Reference child-only wrappers as well to keep strict unused warnings.
    wrappers = re.findall(rb"static RdVal (rd_jp_\d+)\(RdVal s\);", protos)
    assert wrappers == [f"rd_jp_{i}".encode() for i in range(len(wrappers))]
    print(f"{len(set(names.split()))} root IDs, {len(wrappers)} helpers, "
          f"{len(protos)} prototype and {len(defs)} definition bytes matched")
    header += b"static RdVal (*const roots[])(RdVal) = {" + b", ".join(names.split()) + b"};\n"
    extra = b"".join(b"    (void)" + w + b";\n" for w in wrappers if w not in names.split())
    runner = tmp / "runner.c"
    runner.write_bytes(header + RUNNER.encode().replace(b"    rd_init", extra + b"    rd_init"))
    runtime = Path("crates/rodeo/runtime")
    binary = tmp / "runner"
    flags = ["-std=c11", "-O2", "-pthread", "-I", runtime]
    if os.getenv("SANITIZE") == "1":
        flags += ["-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                  "-fno-omit-frame-pointer"]
    obj = tmp / "runner.o"
    subprocess.run([cc, *flags, "-Wall", "-Wextra", "-Wconversion", "-Wshadow", "-Wpedantic",
                    "-Werror", "-c", runner, "-o", obj], check=True)
    subprocess.run([cc, *flags, obj, runtime / "rodeo_rt.c", "-lm", "-o", binary], check=True)
    return binary


def run(tmp, probe, rodeo):
    cc = os.getenv("CC", "cc")
    ref, program, src = reference(tmp, rodeo, cc)
    binary = candidate(tmp, probe, cc, program, src)
    path = tmp / "data.json"
    successes = failures = 0
    for i, data, valid in fixtures():
        path.write_bytes(data)
        a, b = [subprocess.run([exe, str(i), path], capture_output=True, timeout=20)
                for exe in (ref, binary)]
        assert a.returncode == int(not valid), (ROOTS[i], data[:100], a)
        if i == len(ROOTS) - 1:
            assert a.stdout == (b"0\n" if data == b"[]" else b"50000\n")
        assert (a.returncode, a.stdout, a.stderr) == (b.returncode, b.stdout, b.stderr), (
            ROOTS[i], data[:100], a, b)
        if valid:
            successes += 1
        else:
            failures += 1
    print(f"{successes} valid and {failures} malformed JSON results matched")


if __name__ == "__main__":
    with TemporaryDirectory() as directory:
        run(Path(directory), sys.argv[1], sys.argv[2])
