# Embedding the shared runtime

Build `generate.c` with a host C11 compiler. It reads the runtime files in
binary mode and writes a new C translation unit containing byte arrays and
their lengths. It rejects missing or empty inputs and existing outputs.
Use a fresh output path and replace the build target only after success.
Keep generated files under `target/`.

These example rules use paths relative to the repository root.

```make
HOSTCC ?= cc
rt := crates/rodeo/runtime
gen := target/c11/embed-runtime
embedded := target/c11/runtime_source.c

$(gen): compiler/embed/generate.c
	mkdir -p $(@D)
	$(HOSTCC) -std=c11 $< -o $@

$(embedded): $(gen) $(rt)/rodeo_rt.c $(rt)/rodeo_rt.h
	@set -eu; d=$$(mktemp -d "$(@D)/embed.XXXXXXXX"); \
	trap 'rm -rf "$$d"' EXIT; \
	$(gen) $(rt)/rodeo_rt.c $(rt)/rodeo_rt.h "$$d/source.c"; \
	mv "$$d/source.c" "$@"

target/c11/runtime_source.o: $(embedded) compiler/embed/runtime_source.h
	$(CC) -std=c11 -Icompiler/embed -c $< -o $@
```

Link `runtime_source.o` into the compiler once. Include `runtime_source.h`
and use `rdc_runtime_source.runtime_c` and `rdc_runtime_source.runtime_h`
as immutable `data` and `len` pairs for both cache inputs and file writes.
Lengths exclude any terminator. The current native driver takes a trusted
runtime directory, so the test extracts the two files into a private
directory before calling it. Compiling a Rodeo program still requires a C
toolchain. The production Rust CLI is unchanged.

From the repository root run `sh compiler/embed/test.sh`. It checks
determinism, error cleanup, binary round trips and native success and error
behavior. With libcurl development files installed, run
`RDC_TEST_HTTP=1 sh compiler/embed/test.sh` to build and exercise the HTTP
runtime with an empty URL and no network request.
