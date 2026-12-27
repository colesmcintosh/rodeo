#!/bin/sh
# Run after reviewing the script. Install only Rodeo into a user-owned directory.
set -eu

fail() {
    printf 'error: %s\n' "$1" >&2
    exit 1
}

install_rodeo() (
    version=0.1.1
    case "$(uname -s)-$(uname -m)" in
        Linux-x86_64)
            target=x86_64-unknown-linux-musl
            digest=20401dc5bc3092f28bcb9ade8ef113db12395a5121469e99807b26d07035b5ad ;;
        Darwin-arm64)
            target=aarch64-apple-darwin
            digest=068ef049e201e60703d8866d08fc8dc884b4b8066a7b869577cf1369e3558a39 ;;
        *) fail "no binary for this platform. See https://github.com/colesmcintosh/rodeo/blob/main/INSTALL.md#build-from-source" ;;
    esac

    bin=${RODEO_BIN_DIR:-"$HOME/.local/bin"}
    case "$bin" in /*) ;; *) fail 'RODEO_BIN_DIR must be an absolute path' ;; esac
    if [ -e "$bin/rodeo" ] || [ -L "$bin/rodeo" ]; then
        fail "$bin/rodeo already exists. Move it first or choose another RODEO_BIN_DIR."
    fi
    if command -v sha256sum >/dev/null 2>&1; then
        check() { sha256sum -c -; }
    elif command -v shasum >/dev/null 2>&1; then
        check() { shasum -a 256 -c -; }
    else
        fail 'install sha256sum or shasum to verify the download'
    fi

    mkdir -p "$bin"
    work=$(mktemp -d "$bin/.rodeo.XXXXXXXX")
    trap 'rm -rf "$work"' EXIT
    CDPATH='' cd "$work"
    url="https://github.com/colesmcintosh/rodeo/releases/download/v$version/rodeo-$target.tar.gz"
    curl -q --proto '=https' --proto-redir '=https' -fsSL "$url" -o rodeo.tar.gz
    printf '%s  rodeo.tar.gz\n' "$digest" | check || fail 'Rodeo checksum mismatch'
    tar -xzf rodeo.tar.gz rodeo
    chmod 755 rodeo
    test "$(./rodeo --version)" = "rodeo $version" || fail 'unexpected Rodeo version'
    ln ./rodeo "$bin/rodeo"
    printf 'Installed Rodeo %s at %s/rodeo\n' "$version" "$bin"
    case ":$PATH:" in
        *":$bin:"*) ;;
        *) printf 'Add %s to PATH to use rodeo from your shell.\n' "$bin" ;;
    esac
    printf '%s\n' 'New native builds need a C toolchain (cc and linker). HTTP also needs libcurl development files.'
)

install_rodeo
