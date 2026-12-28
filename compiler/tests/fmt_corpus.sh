#!/bin/sh
set -eu
export LC_ALL=C
probe=$1
digest=$2
shift 2

tmp=$(mktemp -d "${TMPDIR:-/tmp}/rodeo-format.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
trap 'exit 1' HUP INT TERM

format_copy() {
    status=0
    "$probe" "$tmp/input.rodeo" > "$tmp/out" 2> "$tmp/err" || status=$?
    if [ "$status" -ne 0 ] || [ -s "$tmp/out" ] || [ -s "$tmp/err" ]; then
        echo "$file: expected silent formatting, got status $status" >&2
        cat "$tmp/err" >&2
        exit 1
    fi
}

# Some inputs (notably workloads.rodeo) change on the first pass.
while IFS= read -r file; do
    cp "../$file" "$tmp/input.rodeo"
    format_copy
    cp "$tmp/input.rodeo" "$tmp/first"
    cat "$tmp/first" >> "$tmp/formatted"
    format_copy
    cmp "$tmp/first" "$tmp/input.rodeo" || { echo "$file: unstable format" >&2; exit 1; }
done < ../crates/rodeo/tests/c_expr/files.txt
printf '%s  %s\n' "$digest" "$tmp/formatted" | "$@" -c -
