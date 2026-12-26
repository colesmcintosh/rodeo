"""Compare selected Rodeo CLI cases. Write JSON to stdout and a summary to stderr."""

import argparse
from dataclasses import dataclass
import hashlib
import json
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
from typing import Optional, Tuple, Union


ROOT = Path(__file__).resolve().parents[1]
HELLO = ROOT / "examples/hello.rodeo"
CSV = ROOT / "cookbook/02-csv-report"
MAIN = "main.rodeo"
Fixture = Union[str, Path]


@dataclass(frozen=True)
class Case:
    name: str
    args: tuple
    status: int = 0
    source: Optional[Fixture] = None
    data: Optional[Path] = None
    output: Optional[Tuple[str, Fixture]] = None
    stdout: Optional[Path] = None
    program: Optional[str] = None


# Small inline inputs from crates/rodeo/tests/{cli,diag,run}.rs and SPEC §§1,4.
BRACE = 'fn main() -> !void {\n    print("hi")\n'
TYPE = "fn main() -> void {\n    let n: i64 = true\n}\n"
UNFORMATTED = 'fn main() -> !void {\nprint("hello")\n}\n'
ARGV = "fn main() -> !void {\n    for arg: str in env.args() { print(arg) }\n}\n"
VERSION = Case("version", ("--version",))
TIERS = {
    "cli": [
        VERSION,
        Case("help", ("help",)),
        Case("alias", ("check", "--help")),
        Case("unknown", ("gallop",), 2),
        Case("missing-file-argument", ("ride",), 2),
    ],
    "check": [
        Case("hello", ("rope", MAIN), source=HELLO),
        Case("recipe", ("check", "--json", MAIN), source=CSV / MAIN),
        Case("semicolon", ("rope", "--json", MAIN), 1,
             'fn main() -> void {\n    print("hi");\n}\n'),
        Case("unclosed", ("rope", MAIN), 1, BRACE),
        Case("type", ("check", "--json", MAIN), 1, TYPE),
        Case("suggestion", ("rope", MAIN), 1, 'fn main() -> !void {\n    prnt("hi")\n}\n'),
    ],
    "fmt": [
        Case("indent", ("fmt", MAIN), source=UNFORMATTED, output=(MAIN, HELLO)),
        Case("unclosed", ("wrangle", MAIN), 1, BRACE, output=(MAIN, BRACE)),
    ],
    "ride": [
        Case("argv", ("run", MAIN, "--", "--help", "--", "-h", "", "two words"), source=ARGV),
        Case("csv", ("ride", MAIN, "--", "sales.csv", "report.txt"),
             source=CSV / MAIN, data=CSV / "sales.csv", stdout=CSV / "expected.txt",
             output=("report.txt", CSV / "report.expected.txt")),
        Case("error", ("ride", MAIN), 1, ROOT / "examples/wordcount.rodeo"),
    ],
    "brand": [
        Case("hello", ("brand", MAIN, "-o", "hello"), source=HELLO, program="hello"),
        Case("type", ("build", MAIN, "-o", "bad"), 1, TYPE, program="bad"),
    ],
}


def content(fixture):
    return fixture.read_bytes() if isinstance(fixture, Path) else fixture.encode()


def inputs(case):
    files = {}
    if case.source is not None:
        files[MAIN] = content(case.source)
    if case.data:
        files[case.data.name] = case.data.read_bytes()
    return files


def decode(data):
    # Keep CRs, trailing newlines and even invalid UTF-8 distinct in the JSON report.
    return data.decode("utf-8", "surrogateescape")


def invoke(argv, cwd, env):
    with subprocess.Popen(argv, cwd=cwd, env=env, stdin=subprocess.DEVNULL,
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                          start_new_session=True) as proc:
        try:
            out, err = proc.communicate(timeout=30)
        except subprocess.TimeoutExpired:
            # A hung ride can have a compiler or a running program still attached.
            os.killpg(proc.pid, signal.SIGKILL)
            proc.communicate()
            raise
    return {"status": proc.returncode, "stdout": decode(out), "stderr": decode(err)}


def run(exe, case, files):
    with tempfile.TemporaryDirectory(prefix="rodeo-parity-") as temp:
        root = Path(temp).resolve()
        cwd = root / "work"
        cwd.mkdir()
        env = {"PATH": os.environ.get("PATH", os.defpath), "LC_ALL": "C", "TZ": "UTC"}
        if "CC" in os.environ:
            env["CC"] = os.environ["CC"]
        for key in ("HOME", "TMPDIR", "RODEO_CACHE", "XDG_CACHE_HOME"):
            directory = root / key
            directory.mkdir(mode=0o700)
            env[key] = str(directory)
        for name, content in files.items():
            (cwd / name).write_bytes(content)

        result = invoke([exe, *case.args], cwd, env)
        if case.output:
            name, _ = case.output
            path = cwd / name
            regular = not path.is_symlink() and path.is_file()
            result[name] = decode(path.read_bytes()) if regular else None
        if case.program:
            path = cwd / case.program
            if not os.path.lexists(path):
                result["program"] = "absent"
            elif path.is_symlink() or not path.is_file() or not os.access(path, os.X_OK):
                result["program"] = "invalid"
            elif case.status or result["status"]:
                result["program"] = "unexpected"
            else:
                result["program"] = invoke([path], cwd, env)
        return result


def provenance(exe, revision):
    return {
        "path": str(exe),
        "revision": revision,
        "sha256": hashlib.sha256(exe.read_bytes()).hexdigest(),
        "version": run(exe, VERSION, {}),
    }


def validate_reference(case, result):
    if result["status"] != case.status:
        raise ValueError(f"expected reference exit {case.status}, got {result}")
    if case == VERSION and not result["stdout"].startswith("rodeo "):
        raise ValueError(f"invalid reference version: {result}")
    if "--json" in case.args:
        doc = json.loads(result["stdout"])
        if not isinstance(doc, dict) or doc.get("ok") is not (case.status == 0):
            raise ValueError(f"invalid reference status: {doc}")
        diagnostics = doc.get("diagnostics")
        if not isinstance(diagnostics, list) or bool(diagnostics) != bool(case.status):
            raise ValueError(f"invalid reference diagnostics: {doc}")
    if case.stdout and result["stdout"] != decode(content(case.stdout)):
        raise ValueError(f"reference stdout differs from {case.stdout}: {result}")
    if case.output:
        name, expected = case.output
        if result[name] != decode(content(expected)):
            raise ValueError(f"unexpected reference file {name}: {result}")
    if case.program:
        expected = "absent" if case.status else {
            "status": 0, "stdout": decode(HELLO.with_suffix(".out").read_bytes()), "stderr": "",
        }
        if result["program"] != expected:
            raise ValueError(f"unexpected reference build: {result}")


def compare(args):
    tiers = [tier for tier in TIERS if "all" in args.tier or tier in args.tier]
    reference = provenance(args.reference, args.reference_rev)
    validate_reference(VERSION, reference["version"])
    candidate = provenance(args.candidate, args.candidate_rev)
    mode = "self-check" if reference["sha256"] == candidate["sha256"] else "comparison"
    cases = []
    failed = 0
    for tier in tiers:
        for case in TIERS[tier]:
            label = f"{tier}/{case.name}"
            files = inputs(case)
            try:
                if case == VERSION:
                    left, right = reference["version"], candidate["version"]
                else:
                    left = run(args.reference, case, files)
                    validate_reference(case, left)
                    right = run(args.candidate, case, files)
            except (ValueError, OSError, subprocess.TimeoutExpired) as error:
                raise ValueError(f"{label}: {error}") from error
            differences = [key for key in left if left[key] != right[key]]
            if differences:
                print(f"FAIL {label}: {', '.join(differences)}", file=sys.stderr)
                failed += 1
            cases.append({
                "case": label, "args": case.args,
                "inputs_sha256": {k: hashlib.sha256(v).hexdigest() for k, v in files.items()},
                "reference": left, "candidate": right, "differences": differences,
            })
    report = {
        "mode": mode, "reference": reference, "candidate": candidate,
        "tiers": tiers, "unselected": [t for t in TIERS if t not in tiers],
        "cases": cases, "failed": failed,
    }
    print(json.dumps(report, indent=2))
    print(f"{mode} [{', '.join(tiers)}]: {len(cases) - failed}/{len(cases)} cases matched",
          file=sys.stderr)
    return int(failed != 0)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reference", required=True, type=Path)
    parser.add_argument("--candidate", required=True, type=Path)
    parser.add_argument("--reference-rev", help="source revision of the reference build")
    parser.add_argument("--candidate-rev", help="source revision of the candidate build")
    parser.add_argument("--tier", action="append", choices=[*TIERS, "all"], required=True)
    args = parser.parse_args()
    try:
        args.reference = args.reference.resolve(strict=True)
        args.candidate = args.candidate.resolve(strict=True)
        return compare(args)
    except (ValueError, OSError, subprocess.TimeoutExpired) as error:
        parser.error(str(error))


if __name__ == "__main__":
    sys.exit(main())
