#!/bin/bash
# Exercise only the contents of the archive, away from the source tree and Cargo.
set -eu
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
tar -xzf "$1" -C "$tmp"
cd "$tmp"
test -s LICENSE
test -s THIRD-PARTY.txt
mkdir bin
for tool in cc as ld; do
    ln -s "$(command -v "$tool")" "bin/$tool"
done
clean() { env -i HOME="$tmp" PATH="$tmp/bin" "$@"; }
test "$(clean ./rodeo --version)" = "rodeo $2"
clean ./rodeo rope hello.rodeo
echo 'Cold run'
time env -i HOME="$tmp" PATH="$tmp/bin" ./rodeo ride hello.rodeo > cold
test "$(cat cold)" = hello
echo 'Warm run without a C compiler'
time env -i HOME="$tmp" PATH=/nonexistent ./rodeo ride hello.rodeo > warm
cmp cold warm
clean ./rodeo brand hello.rodeo -o hello
test "$(env -i PATH=/nonexistent ./hello)" = hello
if env -i HOME="$tmp" PATH=/nonexistent ./rodeo brand hello.rodeo -o missing 2> error; then
    exit 1
fi
grep E0401 error
wc -c rodeo hello
file rodeo hello
case "$(uname -s)" in
    Linux)
        readelf -d rodeo > dynamic
        if grep NEEDED dynamic; then exit 1; fi
        ldd hello > libraries ;;
    Darwin)
        codesign --verify ./rodeo
        otool -L rodeo
        otool -L hello > libraries ;;
esac
cat libraries
if grep -i curl libraries; then exit 1; fi
