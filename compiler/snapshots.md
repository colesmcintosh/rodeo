# C11 REPL snapshot decoder

[`rdc_read_snapshot`](snap.h) decodes a complete byte slice from the
[runtime writer](../crates/rodeo/runtime/rodeo_rt.c) into named bindings.
It implements the binary reader in the
[frozen reference](https://github.com/colesmcintosh/rodeo/blob/e7d86308cdbdfdaebd032302244830ae95ac5271/crates/rodeo/src/snap.rs).
Reconstructing typed Rodeo literals is a separate step.

Pass a fresh `RdcSnapshot` and keep the input unchanged during the call.
A null return indicates success. The snapshot owns its arrays and all
UTF-8 bytes, including embedded NULs. Use `RdcText.len` when reading them.
Empty slices can have null pointers. Release with `rdc_snapshot_free`.
On failure, the function returns a static message and clears the result.

## Compatibility

- `RDSN` precedes a little-endian u32 binding count. Strings use u32 byte
  lengths. Container lengths count entries. Integers, durations and binary64
  bits use eight little-endian bytes. The decoder assumes binary64 doubles
  with the host integer byte order and at least 32-bit `size_t`.
- Binding, field and map entry order and duplicates are preserved. Any
  nonzero map key flag selects a string. Any nonzero boolean is true.
  `Err` embeds a struct body without a tag. Tag 12 becomes void. Larger
  tags become `Other` without consuming payload. Trailing bytes are ignored.
- A validation pass checks strings and structure in input order before
  allocating one aligned buffer. A second pass fills it. Oversized layouts
  and allocation failures return `out of memory`.
- The C decoder limits recursion to 256 nested wire value tags, counting
  the top-level value as one. A further tag returns `snapshot nesting limit
  exceeded`. The implicit struct inside `Err` adds no tag. The Rust reader
  recurses without a bound. Sibling counts do not affect recursion depth.

## Run from the repository root

```sh
set -eu
mkdir -p target/c11
flags="-std=c11 -Wall -Wextra -Wpedantic -Werror -O2 -UNDEBUG"
cc $flags compiler/snap.c compiler/tests/snap.c -o target/c11/snap-test
target/c11/snap-test
cc $flags -Dmalloc=fail_alloc -c compiler/snap.c -o target/c11/snap-oom.o
cc $flags -DFAIL_ALLOC compiler/tests/snap.c target/c11/snap-oom.o -o target/c11/snap-oom
target/c11/snap-oom
```

For sanitizer checks append `-O1 -g -fsanitize=address,undefined
-fno-omit-frame-pointer -fno-sanitize-recover=all` to `flags` before compiling.
The decoder and tests use only `lexer.h` for `RdcText`. The runtime writer
fixture separately links the existing runtime.

```sh
cc -std=c11 compiler/tests/snap_writer.c crates/rodeo/runtime/rodeo_rt.c -pthread -lm -o target/c11/snap-writer
cc $flags compiler/snap.c compiler/tests/snap_dump.c -o target/c11/snap-dump
target/c11/snap-writer target/c11/snap.bin
target/c11/snap-dump < target/c11/snap.bin
```

`cargo test --locked -p rodeo --test c_snap` compares decoded values,
float bits and exact error strings with Rust. It covers the runtime fixture,
all its truncated prefixes, trailing bytes and additional malformed inputs.
The comparison probe accepts up to 64 KiB on stdin. This test limit does
not apply to the decoder.
