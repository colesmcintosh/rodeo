#!/bin/sh
# Mirror c_expr/block.rs. Each body is parsed with its own source coordinates.
set -eu
export LC_ALL=C
probe=$1
extract=$2
shift 2
cases=../crates/rodeo/tests/c_expr
tmp=$(mktemp -d "${TMPDIR:-/tmp}/rodeo-block.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
trap 'exit 1' HUP INT TERM

check_block() {
    status=0
    "$probe" "$2" > "$tmp/dump" 2> "$tmp/err" || status=$?
    if [ "$status" -ne "$1" ] || [ -s "$tmp/err" ]; then
        printf 'Block <%s>: expected status %s and empty stderr, got %s\n' "$2" "$1" "$status" >&2
        cat "$tmp/err" >&2
        exit 1
    fi
    printf '%s\000%s\000' "$2" "$status" >> "$tmp/block.out"
    cat "$tmp/dump" >> "$tmp/block.out"
    printf '\000' >> "$tmp/block.out"
}

n=0
while IFS= read -r file; do
    n=$((n + 1))
    mkdir "$tmp/$n"
    source=$(cat "../$file" && printf .)
    (cd "$tmp/$n" && "$extract" "${source%.}") || {
        echo "Cannot extract function bodies from $file" >&2
        exit 1
    }
    for body in "$tmp/$n"/*.body; do
        [ -f "$body" ] || continue
        # Bodies end with a closing brace.
        src=$(cat "$body")
        check_block 0 "$src"
    done
done < "$cases/files.txt"

# STATUS:SOURCE with escaped CR/LF.
while IFS= read -r line; do
    case $line in
        [01]:*) src=$(printf '%b.' "${line#*:}") ;;
        *) echo "Invalid block fixture: $line" >&2; exit 1 ;;
    esac
    check_block "${line%%:*}" "${src%.}"
done < "$cases/block_cases.txt"

# Depth depends on statement context. Recovery changes the remaining budget.
prefix=$(printf '%0252d' 0 | tr 0 '!')
for want in 0 0 1; do
    check_block "$want" "{${prefix}x
return}"
    check_block 0 "{if ${prefix}x {}
return}"
    prefix="!$prefix"
done
check_block 1 "{${prefix#!}x
${prefix#!!}x
return}"

opens=
closes='}'
i=0
while [ "$i" -lt 255 ]; do
    opens="${opens}if x {"
    closes="$closes}"
    i=$((i + 1))
done
check_block 0 "{${opens}return$closes"
check_block 1 "{${opens}f()$closes"

(cd "$tmp" && "$@" -c -) < "$cases/block.sha256"
