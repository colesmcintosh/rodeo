#!/bin/sh
# Run from the repository root with an optional RDC_TEST_HTTP=1.
set -eu
CC=${CC:-cc}
export CC
dir=$(mktemp -d "${TMPDIR:-/tmp}/rdc-embed.XXXXXXXX")
trap 'rm -rf "$dir"' EXIT
trap 'exit 1' HUP INT TERM
rt=crates/rodeo/runtime
src=compiler/embed

build_test() {
    "$CC" -std=c11 -Wall -Wextra -Wpedantic -Werror -O2 -I"$src" \
        "$src/test.c" compiler/driver.c "$dir/runtime.c" -o "$dir/test"
}

reject() {
    if "$dir/gen" "$@" 2>"$dir/error"; then
        echo "Unexpected success" >&2
        exit 1
    fi
    test -s "$dir/error"
}

"$CC" -std=c11 -Wall -Wextra -Wpedantic -Werror -O2 "$src/generate.c" -o "$dir/gen"
"$dir/gen" "$rt/rodeo_rt.c" "$rt/rodeo_rt.h" "$dir/runtime.c"
"$dir/gen" "$rt/rodeo_rt.c" "$rt/rodeo_rt.h" "$dir/repeat.c"
reject "$rt/rodeo_rt.c" "$rt/rodeo_rt.h" "$dir/repeat.c"
cmp "$dir/runtime.c" "$dir/repeat.c"
reject "$dir/missing" "$rt/rodeo_rt.h" "$dir/partial.c"
test ! -e "$dir/partial.c"
: > "$dir/empty"
reject "$rt/rodeo_rt.c" "$dir/empty" "$dir/partial.c"
test ! -e "$dir/partial.c"

build_test
mkdir "$dir/run"
(cd "$dir/run" && ../test)
for file in rodeo_rt.c rodeo_rt.h; do
    cmp "$rt/$file" "$dir/run/$file"
done
"$dir/run/hello" > "$dir/stdout"
cmp examples/hello.out "$dir/stdout"
status=0
"$dir/run/failure" > "$dir/stdout" 2> "$dir/stderr" || status=$?
test "$status" = 1
test ! -s "$dir/stdout"
printf 'error: bad\n' | cmp - "$dir/stderr"
if [ -n "${RDC_TEST_HTTP:-}" ]; then "$dir/run/http"; fi

# Include NULs, non-ASCII bytes, CRLF, trigraphs and no final newline.
printf '\000\377??/\r\n"\\tail' > "$dir/input"
printf '\200' > "$dir/header"
mv "$dir/runtime.c" "$dir/real.c"
"$dir/gen" "$dir/input" "$dir/header" "$dir/runtime.c"
build_test
(cd "$dir" && RDC_EXTRACT_ONLY=1 ./test)
cmp "$dir/input" "$dir/rodeo_rt.c"
cmp "$dir/header" "$dir/rodeo_rt.h"
