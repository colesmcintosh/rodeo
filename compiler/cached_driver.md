# Cached native builds

The standalone C API accepts already-emitted C and the exact runtime bytes
to be compiled. It does not select a cache location, emit code, or change the
production CLI. Open a private directory with `rdc_cache_open_at` under a
trusted parent. Keep inputs, environment, compiler and working directory
stable throughout the call.

- With a null destination, `rdc_compile_cached` returns an open descriptor.
  Pass it to `rdc_run_cached` with an argv array and close it when done.
  A successful program returns `RDC_DRIVER_OK`. For `RDC_DRIVER_RUN`, detail
  is a nonzero exit status or a negative signal. A future CLI must map a
  signal to exit 1 and render the reference crash message.
- A trusted explicit destination always requires a live compiler and a
  fresh link. Only runtime objects are reused or published. The destination
  is replaced by rename on success.
- Compilation uses the same argument builder as `rdc_compile_c`. The fixed
  flags and optional curl mode enter both c1 keys. Always provide the Rodeo
  version. The runtime source still supplies its HTTP User-Agent version.

## Cache protocol

A provisional c1 program key includes the effective CC and all program
inputs with empty compiler version streams. Its `.hint` file contains that
key (including its trailing NUL) followed by the bounded toolchain record.
The record selects a compiler scope and restores the version streams.
Recompute the full key and validate the artifact within that scope before
returning a hit. Missing compilers permit only this validated program path.
A malformed hint requires a fresh probe. Unsafe entries fail closed.

On a miss, probe the compiler, lock the provisional program key and check
again. An object lock in the root serializes runtime compilation across
programs. Artifact publication uses separate locks inside the compiler
scope. Recheck the compiler after compiling and linking. Replace the hint
by rename only after publishing the complete program. A compiler that
rejects `--version` or exceeds the record limit can still build uncached.
Probe timeouts and missing compilers are errors.

## Limits

- Use separate roots for different wrapper configurations, SDKs, external
  tools and environment-dependent flags. A matching executable fingerprint
  cannot establish that these inputs are unchanged. An offline hit uses
  the last successful record for that CC and program.
- Trust the cache owner, compiler and temporary directory. Checksums detect
  corruption. They cannot authenticate files modified by the owner.
  Serialize same-key operations within a process because POSIX record
  locks coordinate processes. Rename provides atomic visibility. A power
  loss can still lose a directory update.
- Link and run from private copies of verified descriptors so neither
  operation reopens a cache path. The run helper needs an executable
  `TMPDIR` (default `/tmp`) and does not promise a stable executable path.

## Standalone checks

From the repository root, build and run with a C11 compiler.

```sh
mkdir -p target/c11
cc -std=c11 -Wall -Wextra -Wpedantic -Werror -UNDEBUG -O2 \
  compiler/cached_driver.c compiler/driver.c compiler/cache.c \
  compiler/cache_key.c compiler/toolchain.c compiler/tests/cached_driver.c \
  -o target/c11/test-cached_driver
target/c11/test-cached_driver
# Optional when libcurl development files are installed
RDC_TEST_HTTP=1 target/c11/test-cached_driver
```

For the separate C component Makefile the extra dependency rule is
`$(out)/test-cached_driver: driver.c cache.c cache_key.c toolchain.c`.
