#!/bin/sh
# Run the same programs, file names and source bytes as c_expr/check.rs.
set -eu
probe=$1
expected=$2
shift 2  # Remaining arguments are Make's SHA-256 command.
cases=../crates/rodeo/tests/c_expr
tmp=$(mktemp -d "${TMPDIR:-/tmp}/rodeo-check.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
trap 'exit 1' HUP INT TERM

check_case() {
    status=0
    "$probe" "$1" "$2" >>"$tmp/output" 2>"$tmp/err" || status=$?
    if [ "$status" -ne "$3" ] || [ -s "$tmp/err" ]; then
        echo "$1: expected status $3 and empty stderr, got status $status" >&2
        cat "$tmp/err" >&2
        exit 1
    fi
}

while IFS= read -r file; do
    # Keep trailing newlines through command substitution.
    text=$(cat "../$file" && printf .)
    check_case "$file" "${text%.}" 0
done < "$cases/files.txt"

newline='
'
while IFS=' ' read -r outcome file; do
    case $outcome in
        ok) want=0 ;;
        error) want=1 ;;
        *) echo "Bad checker fixture header: $outcome $file" >&2; exit 1 ;;
    esac
    text=
    while IFS= read -r line; do
        if [ "$line" = --- ]; then
            # The newline before --- belongs to the separator.
            text=${text%"$newline"}
            line=
            break
        fi
        text=$text$line$newline
    done
    # read leaves a final unterminated line in $line at EOF.
    check_case "$file" "$text$line" "$want"
done < "$cases/check_cases.txt"

# Each dump contains CLI JSON followed by offsets and one JSON record per
# original diagnostic. The CLI alone omits offsets and deduplicates records.
printf '%s  %s\n' "$expected" "$tmp/output" | "$@" -c -
