#!/bin/sh
set -eu
export LC_ALL=C
probe=$1
digest=$2
shift 2

tmp=$(mktemp -d "${TMPDIR:-/tmp}/rodeo-fmt-errors.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
trap 'exit 1' HUP INT TERM

# A stable relative filename is part of the rendered diagnostics.
(
    cd "$tmp"
    path='test 🐴.rodeo'
    printf 'fn f()->void{let n = 1\nq(@)\n}\nstruct S { a T }\n\000' > many
    printf 'enum X {' > brace
    printf 'fn f()->T{"bad\\q"}' > escape
    printf '%8191s🐴//' '' > boundary
    printf '@;|&' > operators
    printf '%8191s\360\237' '' > truncated
    printf '// \355\240\200' > surrogate
    printf 'fn f()->void{ print("a\000b")}\300\200' > overlong
    printf 'struct S { x T }' > field
    printf '\377' > invalid
    {
        printf 'fn f()->T{'
        printf '%200s' '' | tr ' ' '('
        printf 1
        printf '%200s' '' | tr ' ' ')'
        printf '}'
    } > depth

    for src in many brace escape boundary operators truncated surrogate overlong field invalid depth; do
        cp "$src" "$path"
        status=0
        "$probe" "$path" > out 2> err || status=$?
        if [ "$status" -ne 1 ] || [ -s out ] || [ ! -s err ]; then
            echo "$src: expected status 1 and only stderr, got status $status" >&2
            exit 1
        fi
        cmp "$src" "$path"
        # The first diagnostic stream includes a literal NUL.
        cat err >> diagnostics
    done
    printf '%s  diagnostics\n' "$digest" | "$@" -c -
)
