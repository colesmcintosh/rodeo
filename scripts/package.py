"""Package the native Rodeo compiler from the repository root with Rust 1.85.1."""

import gzip
import hashlib
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tarfile


def output(*argv):
    return subprocess.check_output(argv, text=True).strip()


def notices(packages, target):
    # Include upstream notices for the toolchain and target's dependency graph.
    rust = Path(output("rustc", "--print", "sysroot")) / "share/doc/rust"
    yield output("rustc", "-V")
    for filename in ("LICENSE-MIT", "LICENSE-APACHE", "COPYRIGHT"):
        yield (rust / filename).read_text()
    if target.endswith("-musl"):
        yield Path("scripts/musl-1.2.3-COPYRIGHT").read_text()
    for package in sorted(packages, key=lambda p: p["id"]):
        if not package["source"]:
            continue
        yield f'{package["name"]} {package["version"]} ({package["license"]})'
        root = Path(package["manifest_path"]).parent
        files = sorted(p for p in root.iterdir() if p.name.upper().startswith(
            ("LICENSE", "COPYING", "COPYRIGHT", "NOTICE")) and p.is_file())
        if not files:
            raise ValueError(f"Missing license files in {root}")
        for path in files:
            yield path.read_text()


def package(target):
    if target not in ("x86_64-unknown-linux-musl", "aarch64-apple-darwin"):
        raise ValueError(f"Unsupported release target: {target}")
    if not output("rustc", "-V").startswith("rustc 1.85.1 "):
        raise ValueError("Use Rust 1.85.1 and review notices before updating it")
    os.environ.update(CARGO_PROFILE_RELEASE_STRIP="symbols", CARGO_PROFILE_RELEASE_LTO="thin",
                      CARGO_PROFILE_RELEASE_CODEGEN_UNITS="1")
    # Keep build host paths out of panic strings. Use the pinned Rust linker on Linux.
    cargo_home = Path(os.environ.get("CARGO_HOME", Path.home() / ".cargo")).resolve()
    os.environ["CARGO_ENCODED_RUSTFLAGS"] = f"--remap-path-prefix={cargo_home}=/cargo"
    if target.endswith("-musl"):
        os.environ["CARGO_TARGET_X86_64_UNKNOWN_LINUX_MUSL_LINKER"] = "rust-lld"
    subprocess.run(["cargo", "build", "--release", "--locked", "--target", target,
                    "--bin", "rodeo"], check=True)
    metadata = json.loads(output("cargo", "metadata", "--format-version=1", "--locked",
                                 "--filter-platform", target))
    binary = Path(metadata["target_directory"]) / target / "release/rodeo"
    version = next(p["version"] for p in metadata["packages"] if p["name"] == "rodeo")
    if output(binary, "--version") != f"rodeo {version}":
        raise ValueError("Compiler version differs from the manifest")
    archive = Path(f"dist/rodeo-{target}.tar.gz")
    archive.parent.mkdir(exist_ok=True)
    members = {
        "rodeo": binary.read_bytes(),
        "LICENSE": Path("LICENSE").read_bytes(),
        "THIRD-PARTY.txt": "\n".join(notices(metadata["packages"], target)).encode(),
        "hello.rodeo": Path("examples/hello.rodeo").read_bytes(),
    }
    # Normalize owner, time, permissions and order on both BSD and GNU hosts.
    with gzip.GzipFile(archive, "wb", mtime=0) as stream:
        with tarfile.open(fileobj=stream, mode="w", format=tarfile.USTAR_FORMAT) as tar:
            for name, data in members.items():
                info = tarfile.TarInfo(name)
                info.mode = 0o755 if name == "rodeo" else 0o644
                info.size = len(data)
                tar.addfile(info, io.BytesIO(data))
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    print(f"{archive.name}  {archive.stat().st_size} bytes  sha256 {digest}")
    print(f"rodeo {version}  {binary.stat().st_size} bytes")


if __name__ == "__main__":
    package(sys.argv[1])
