#!/bin/sh
# Mirror c_expr.rs. Disable globbing so the multiplication operator stays literal.
set -efu
probe=$1
shift
cases=../crates/rodeo/tests/c_expr
tmp=$(mktemp -d "${TMPDIR:-/tmp}/rodeo-expr.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
trap 'exit 1' HUP INT TERM

check_expr() {
    status=0
    "$probe" "$2" > "$tmp/dump" 2> "$tmp/err" || status=$?
    if [ "$status" -ne "$1" ] || [ -s "$tmp/err" ]; then
        printf 'Expression <%s>: expected status %s and empty stderr, got %s\n' "$2" "$1" "$status" >&2
        cat "$tmp/err" >&2
        exit 1
    fi
    # Frame the source, status and full AST/diagnostic records independently.
    printf '%s\000%s\000' "$2" "$status" >> "$tmp/expr.out"
    cat "$tmp/dump" >> "$tmp/expr.out"
    printf '\000' >> "$tmp/expr.out"
}

ops='+ - * / % < <= > >= == != && ||'
for a in $ops; do
    for b in $ops; do
        check_expr 0 "x $a y $b z"
    done
done

# STATUS:SOURCE with escaped CR/LF. Preserve even trailing newlines.
while IFS= read -r line; do
    case $line in
        [01]:*) src=$(printf '%b.' "${line#*:}") ;;
        *) echo "Invalid expression fixture: $line" >&2; exit 1 ;;
    esac
    check_expr "${line%%:*}" "${src%.}"
done < "$cases/expr_cases.txt"

left=$(printf '%0127d' 0 | tr 0 '(')
right=$(printf '%0127d' 0 | tr 0 ')')
check_expr 0 "${left}x$right"
check_expr 1 "(${left}x$right)"

# Generic arguments and unary operators exhaust the depth budget differently.
prefix=$(printf '%0253d' 0 | tr 0 '!')
check_expr 0 "${prefix}x"
check_expr 0 "f<${prefix}T>()"
check_expr 0 "!${prefix}x"
check_expr 1 "f<!${prefix}T>()"
check_expr 1 "!!${prefix}x"
check_expr 1 "f<!!${prefix}T>()"

(cd "$tmp" && "$@" -c -) < "$cases/expr.sha256"
