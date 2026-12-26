"""Compare a C probe against the reference Rodeo executable on disposable files."""
from pathlib import Path
import os
import resource
import signal
import subprocess
import sys
import tempfile


def small_file_limit():
    # Let the kernel return EFBIG after truncation instead of killing the writer.
    signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
    resource.setrlimit(resource.RLIMIT_FSIZE, (8, 8))


def invoke(command, path, limit=False):
    result = subprocess.run(
        [*command, path], capture_output=True, timeout=20,
        preexec_fn=small_file_limit if limit else None,
    )
    assert result.returncode in (0, 1), (command, result)
    assert not result.stdout, result
    assert bool(result.stderr) == bool(result.returncode), result
    return result.returncode, result.stdout, result.stderr


def compare(commands, path, source, expected, mode=0o640, limit=False):
    results = []
    for command in commands:
        path.write_bytes(source)
        path.chmod(mode)
        os.utime(path, (1000000000, 1000000000))
        before = path.stat()
        try:
            output = invoke(command, path, limit)
            after = path.stat()
            assert before.st_ino == after.st_ino and before.st_mode == after.st_mode
        finally:
            path.chmod(0o600)
        data = path.read_bytes()
        results.append((output, data))
        assert output[0] == expected, (command, output)
        if limit:
            assert len(data) <= 8
        elif expected:
            assert data == source and before.st_mtime_ns == after.st_mtime_ns
        else:
            assert before.st_mtime_ns != after.st_mtime_ns
            assert invoke(command, path) == output
            assert path.read_bytes() == data
    assert results[0] == results[1], (path, source[:100], results)
    return results[0][1]


def run(commands, work):
    root = Path(__file__).resolve().parents[2]
    path = work / "test 🐴.rodeo"
    sources = [file for directory in ("examples", "cookbook", "benchmarks/rodeo")
               for file in (root / directory).rglob("*.rodeo")]
    assert sources
    for file in sources:
        compare(commands, path, file.read_bytes(), 0)

    valid = b'fn f()->void{ print("a\0b")}'
    canonical = b'fn f() -> void {\n    print("a\0b")\n}\n'
    assert compare(commands, path, valid, 0) == canonical
    for data in (
        b"", b"// only comments\r\n", b"fn f()->T{return undefined(2)}",
        b" " * 8192, b" " * 16384 + valid,
    ):
        compare(commands, path, data, 0)

    for data in (
        b"fn f()->void{let n = 1\nq(@)\n}\nstruct S { a T }\n\0",
        b"struct S { x T }", b"enum X {", b"fn f()->T{\"bad\\q\"}",
        b" " * 8191 + "🐴".encode() + b"//",
        b"@;|&", b"fn f()->T{" + b"(" * 200 + b"1" + b")" * 200 + b"}",
        b"\xff", b"// \xed\xa0\x80", valid + b"\xc0\x80", b" " * 8191 + b"\xf0\x9f",
    ):
        compare(commands, path, data, 1)

    alias = work / "link"
    alias.symlink_to(path)
    assert compare(commands, alias, valid, 0) == canonical
    assert alias.is_symlink() and path.read_bytes() == canonical
    for target in (work, work / "missing", path / "child", work / ("a" * 512)):
        first, second = [invoke(command, target) for command in commands]
        assert first == second and first[0] == 1, (first, second)

    if os.geteuid() != 0:
        compare(commands, path, canonical, 1, mode=0o400)
        compare(commands, path, valid, 1, mode=0)
    compare(commands, path, valid, 1, limit=True)
    compare(commands, path, valid * 2048, 1, limit=True)
    print(f"Matched {len(sources)} repository files and formatting/error fixtures")


if __name__ == "__main__":
    probe, reference = sys.argv[1:]
    with tempfile.TemporaryDirectory() as directory:
        run([[reference, "fmt"], [probe]], Path(directory))
