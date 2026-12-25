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

need cargo "Rust from https://rustup.rs"
need cc "a C compiler such as clang or gcc"

ROOT=$(CDPATH= cd -- "$(dirname "$0")" && pwd)
cargo install --path "$ROOT/crates/rodeo" --locked --force

echo "installed rodeo to $(command -v rodeo || echo "$HOME/.cargo/bin/rodeo")"
echo "try: rodeo ride examples/hello.rodeo"
