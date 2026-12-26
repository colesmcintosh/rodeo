# Install Rodeo

Use a prebuilt compiler on [Linux x86-64](https://github.com/colesmcintosh/rodeo/releases/download/v0.1.0/rodeo-x86_64-unknown-linux-musl.tar.gz) or [Apple silicon macOS](https://github.com/colesmcintosh/rodeo/releases/download/v0.1.0/rodeo-aarch64-apple-darwin.tar.gz). Neither needs Rust, Cargo, or a checkout.

## Quick install

[Review the installer](docs/install.sh) or use the manual steps below. The script checks a pinned SHA-256 before unpacking and installs only `rodeo`. It leaves existing files and shell settings alone. Set `RODEO_BIN_DIR` to another absolute path to change the destination.

```sh
curl -fsSL https://colesmcintosh.github.io/rodeo/install.sh | sh
export PATH="$HOME/.local/bin:$PATH"
rodeo --version
```

## Run a program

`rodeo rope` checks types and `rodeo wrangle` formats source without a C compiler. Rodeo emits C for native execution. New builds with `ride`, `brand`, or the REPL need a C11 compiler, linker, system headers, and thread support. A cached `ride` reuses the existing executable.

- On Debian or Ubuntu, use `build-essential`. HTTP programs also need `libcurl4-openssl-dev`.
- On macOS, use Xcode Command Line Tools (`xcode-select --install`). The SDK includes curl headers.
- If your compiler is named differently, set `CC` to its executable, for example `export CC=clang`.

```sh
printf 'fn main() -> !void {\n    print("hello")\n}\n' > hello.rodeo
rodeo rope hello.rodeo
rodeo ride hello.rodeo
rodeo brand hello.rodeo -o hello
./hello
```

You can run the resulting program without Rodeo, Rust, or the C compiler on a compatible system. It uses the platform's system libraries and, for HTTP, libcurl.

## Manual download

Download your archive and [SHA256SUMS](https://github.com/colesmcintosh/rodeo/releases/download/v0.1.0/SHA256SUMS) into a fresh directory. The Linux compiler is static. The macOS executable is ad hoc signed and has no Apple notarization. If your device blocks it, follow your organization's software policy or use the source build.

```sh
# Linux x86-64
archive=rodeo-x86_64-unknown-linux-musl.tar.gz
grep -F "  $archive" SHA256SUMS | sha256sum -c -
```

```sh
# macOS on Apple silicon
archive=rodeo-aarch64-apple-darwin.tar.gz
grep -F "  $archive" SHA256SUMS | shasum -a 256 -c -
```

Once the checksum passes, optionally verify provenance with `gh attestation verify "$archive" --repo colesmcintosh/rodeo`. Extract and run the included example.

```sh
tar -xzf "$archive"
./rodeo --version
./rodeo ride hello.rodeo
```

## Build from source

For development or other compatible Unix systems, install Git, Rust 1.85 or later with Cargo, and the C toolchain above. The repository's original installer builds from source.

```sh
git clone https://github.com/colesmcintosh/rodeo.git
cd rodeo
./install.sh
export PATH="$HOME/.cargo/bin:$PATH"
rodeo ride examples/hello.rodeo
```
