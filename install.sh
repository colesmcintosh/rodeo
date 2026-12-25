#!/bin/sh
# Install the Rodeo compiler from this repository.
set -eu

need() {
    if ! command -v "$1" >/dev/null 2>&1; then
        echo "error: missing \`$1\`" >&2
        echo "fix: install $2" >&2
        exit 1
    fi
}

need cargo "Rust 1.85 or later from https://rustup.rs"
need rustc "Rust 1.85 or later from https://rustup.rs"
need cc "a C compiler such as clang or gcc"

# Require rustc 1.85 or later. Distro packages are often older than rustup stable.
rustc_ver=$(rustc --version | awk '{print $2}')
rustc_ver=${rustc_ver%%-*}
IFS=.
set -- $rustc_ver
IFS=
major=${1:-0}
minor=${2:-0}
if [ "$major" -lt 1 ] || { [ "$major" -eq 1 ] && [ "$minor" -lt 85 ]; }; then
    echo "error: rustc $rustc_ver is too old" >&2
    echo "fix: install Rust 1.85 or later from https://rustup.rs" >&2
    exit 1
fi

probe=$(mktemp)
printf '#include <curl/curl.h>\nint main(void){return 0;}\n' > "$probe"
if ! cc -fsyntax-only "$probe" >/dev/null 2>&1; then
    echo "note: libcurl headers were not found; programs that use http will not build" >&2
    echo "fix: install libcurl development files (libcurl4-openssl-dev on Debian/Ubuntu)" >&2
fi
rm -f "$probe"

ROOT=$(CDPATH= cd -- "$(dirname "$0")" && pwd)
cargo install --path "$ROOT/crates/rodeo" --locked --force

BIN="$HOME/.cargo/bin/rodeo"
if command -v rodeo >/dev/null 2>&1; then
    BIN=$(command -v rodeo)
fi
echo "installed rodeo to $BIN"
case ":$PATH:" in
    *":$HOME/.cargo/bin:"*) ;;
    *)
        echo "rodeo is not on PATH in this shell."
        echo "fix: export PATH=\"\$HOME/.cargo/bin:\$PATH\""
        ;;
esac
echo "try: rodeo ride examples/hello.rodeo"
