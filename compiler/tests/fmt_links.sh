#!/bin/sh
set -eu
export LC_ALL=C
probe=$1
tmp=$(mktemp -d "${TMPDIR:-/tmp}/rodeo-links.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
trap 'exit 1' HUP INT TERM

(
    cd "$tmp"
    # Split a valid UTF-8 scalar across the formatter's 8192-byte reads.
    prefix='fn f()->void{print("'
    printf '%*s%s🐴\000b")}' "$((8191 - ${#prefix}))" '' "$prefix" > original
    printf 'fn f() -> void {\n    print("🐴\000b")\n}\n' > expected
    ln original sibling
    ln -s original 'alias file.rodeo'

    # A replacement or rename can silently detach either link.
    for path in 'alias file.rodeo' sibling; do
        "$probe" "$path" > out 2> err
        test ! -s out && test ! -s err || exit 1
        test -L 'alias file.rodeo'
        test original -ef sibling
        cmp expected original
        cmp expected 'alias file.rodeo'
    done
)
