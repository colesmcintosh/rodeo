#!/bin/sh
set -eu
export LC_ALL=C
probe=$1
generator=$2
inputs=$3
dumps=$4
shift 4  # Remaining arguments are Make's SHA-256 command.

tmp=$(mktemp -d "${TMPDIR:-/tmp}/rodeo-lexer.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
trap 'exit 1' HUP INT TERM
mkdir "$tmp/cases"
(cd "$tmp/cases" && "$generator")
cat "$tmp"/cases/* > "$tmp/inputs"
printf '%s  %s\n' "$inputs" "$tmp/inputs" | "$@" -c -

check_case() {
    status=0
    "$probe" < "$1" >> "$tmp/dumps" 2> "$tmp/err" || status=$?
    if [ "$status" -ne "$2" ] || [ -s "$tmp/err" ]; then
        echo "$1: expected status $2 and empty stderr, got status $status" >&2
        cat "$tmp/err" >&2
        exit 1
    fi
}

while IFS= read -r file; do
    check_case "../$file" 0
done < ../crates/rodeo/tests/c_expr/files.txt
for file in "$tmp"/cases/*; do
    case $file in
        *.ok) check_case "$file" 0 ;;
        *.error) check_case "$file" 1 ;;
        *) echo "Unknown lexer fixture: $file" >&2; exit 1 ;;
    esac
done
printf '%s  %s\n' "$dumps" "$tmp/dumps" | "$@" -c -
