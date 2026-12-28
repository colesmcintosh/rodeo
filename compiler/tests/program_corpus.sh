#!/bin/sh
# Run the whole-file parser corpus shared with c_expr/program.rs.
set -eu
probe=$1
expected=$2
shift 2  # Remaining arguments are Make's SHA-256 command.
cases=../crates/rodeo/tests/c_expr
tmp=$(mktemp -d "${TMPDIR:-/tmp}/rodeo-program.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
trap 'exit 1' HUP INT TERM

check_program() {
    status=0
    "$probe" < "$3" > "$tmp/dump" 2> "$tmp/err" || status=$?
    if [ "$status" -ne "$2" ] || [ -s "$tmp/err" ]; then
        echo "$1: expected status $2 and empty stderr, got status $status" >&2
        cat "$tmp/err" >&2
        exit 1
    fi
    # Include the input bytes so even empty dumps and CRLF cases are distinct.
    cat "$3" >> "$tmp/program.out"
    printf '\000%s\000' "$status" >> "$tmp/program.out"
    cat "$tmp/dump" >> "$tmp/program.out"
    printf '\000' >> "$tmp/program.out"
}

while IFS= read -r file; do
    check_program "$file" 0 "../$file"
done < "$cases/files.txt"

# Each line is STATUS:SOURCE with escaped CR and LF. Write directly to
# preserve trailing newlines, including the comment-only fixture.
n=0
while IFS= read -r line; do
    n=$((n + 1))
    case $line in
        [01]:*) printf '%b' "${line#*:}" > "$tmp/input" ;;
        *) echo "Invalid program fixture $n" >&2; exit 1 ;;
    esac
    check_program "program_cases.txt:$n" "${line%%:*}" "$tmp/input"
done < "$cases/program_cases.txt"

# At the limit, then one level too deep followed by valid declarations.
limit=$(printf '%0255d' 0 | tr 0 '!')
printf 'fn f() -> %sT {}' "$limit" > "$tmp/input"
check_program depth-limit 0 "$tmp/input"
printf 'fn f() -> !%sT {} fn g() -> %sT {} struct S {}' "$limit" "$limit" > "$tmp/input"
check_program depth-recovery 1 "$tmp/input"

(cd "$tmp" && "$@" -c -) < "$expected"
