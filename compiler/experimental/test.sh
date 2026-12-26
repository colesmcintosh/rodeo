#!/bin/sh
# Run from the repository root. Pass the frozen Rust executable by absolute path.
set -efu
if [ "$#" -ne 1 ] || [ ! -x "$1" ]; then
    echo "usage: sh compiler/experimental/test.sh /path/to/frozen-rodeo" >&2
    exit 2
fi
ref=$1
case $ref in /*) ;; *) ref=$PWD/$ref ;; esac
dir=$(mktemp -d "${TMPDIR:-/tmp}/rodeo-cli.XXXXXXXX")
case $dir in /*) ;; *) dir=$PWD/$dir ;; esac
trap 'rm -rf "$dir"' EXIT
src=compiler/experimental
version=$(sed -n 's/^version = "\(.*\)"$/\1/p' Cargo.toml)
test -n "$version"
build() {
    # Deliberately split CFLAGS into compiler flags.
    "${CC:-cc}" ${CFLAGS:--O2} -std=c11 -Wall -Wextra -Wpedantic -Werror -UNDEBUG \
        "-DRDC_VERSION=\"$version\"" compiler/cli.c "$src/dispatch.c" "$src/$1.c" -o "$dir/$2"
}
build test test
build main rodeo-experimental
cd "$dir"
./test
count=0
compare() {
    expected=$1
    shift
    a=0 b=0
    "$ref" "$@" </dev/null >ref.out 2>ref.err || a=$?
    ./rodeo-experimental "$@" </dev/null >c.out 2>c.err || b=$?
    if ! { test "$a" = "$expected" && test "$a" = "$b" &&
           cmp ref.out c.out && cmp ref.err c.err; }; then
        echo "terminal mismatch for [$*] (expected $expected, reference $a, C $b)" >&2
        exit 1
    fi
    count=$((count + 1))
}

compare 0
for cmd in help -h --help version -V --version corral pkg; do
    compare 0 "$cmd"
    compare 0 "$cmd" ignored
done
for cmd in ride run brand build wrangle fmt rope check corral pkg saddle repl; do
    compare 0 "$cmd" -h
    compare 0 "$cmd" --help
    case $cmd in ride|run) ;; *) compare 0 "$cmd" file --help ;; esac
done
for cmd in ride run brand build wrangle fmt rope check; do
    compare 2 "$cmd"
    compare 2 "$cmd" --json
done
compare 0 brand -o --help
compare 2 run -- file
compare 2 ride -x --help
compare 2 brand -o path
compare 2 build file -o
compare 2 pack
compare 2 ''
compare 2 "$(printf '\377')"
echo "$count terminal cases matched"

# No installed compiler, file access or backend side effects are required.
printf 'sentinel\n' >original
cp original file
unavailable() {
    name=$1
    shift
    rc=0
    PATH=/nonexistent ./rodeo-experimental "$@" </dev/null >c.out 2>c.err || rc=$?
    test "$rc" = 69 && test ! -s c.out || exit 1
    printf 'error: `rodeo %s` is unavailable in the experimental C CLI\n' "$name" >expected
    cmp expected c.err
}
for cmd in ride run; do unavailable ride "$cmd" file -- --help; done
for cmd in brand build; do unavailable brand "$cmd" file -o output; done
for cmd in wrangle fmt; do unavailable wrangle "$cmd" file; done
for cmd in rope check; do unavailable rope "$cmd" --json file; done
for cmd in saddle repl; do unavailable saddle "$cmd" --json; done
cmp original file
test ! -e output

# Also exercise errors on hosts without /dev/full.
rc=0
./rodeo-experimental -V >&- 2>err || rc=$?
test "$rc" = 101
grep -q 'failed printing to stdout' err
rc=0
./rodeo-experimental pack >out 2>&- || rc=$?
test "$rc" = 2
test ! -s out

if test -c /dev/full && test -w /dev/full; then
    for exe in "$ref" ./rodeo-experimental; do
        rc=0
        "$exe" help >>/dev/full 2>err || rc=$?
        test "$rc" = 101
        grep -q 'failed printing to stdout' err
        rc=0
        "$exe" pack >out 2>>/dev/full || rc=$?
        test "$rc" = 2
        test ! -s out
    done
fi
