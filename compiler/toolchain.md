# Selecting a native toolchain

The Rust reference at `e7d86308` checks the program cache using the effective
`CC` string before consulting the compiler. Only its runtime object key
captures `CC --version`. The archive test removes all compilers from PATH
before a warm `ride`. The C key format includes both version streams for
both kinds of artifact.

## Caller contract

1. Retrieve the last successful version record for the requested program
   and effective CC from trusted private storage. A lookup index can use the
   program inputs with empty version fields in a separate namespace. Treat
   this as a hint. Never execute an index entry or use it to select a command.
2. Call `rdc_toolchain_restore`. For CURRENT or OFFLINE, recompute the full
   c1 program key with the returned fields and all other actual build inputs.
   Look up that exact key under the returned compiler scope. Use only an
   independently validated artifact descriptor. OFFLINE allows this warm
   program hit only. Explicit output builds and links require a live compiler.
3. On a cold build, changed compiler, or invalid record, probe explicitly.
   Restore the new record and require CURRENT. Recheck CURRENT before
   publishing a successful build. Publish the hint after its artifact.
   Failed probes never produce a usable record. The caller owns synchronization,
   trusted storage and publication. This component does no cache I/O.

## Compatibility and limits

The scope hashes the selected path, its resolved location and executable
contents. Even equal version strings cannot reuse a replaced compiler's
scope. Moving to another PATH entry may force a rebuild. A missing compiler
cannot be rechecked, so OFFLINE retains the last verified build's scope
for that CC. Permission failures are errors. The caller must keep the
environment, compiler installation and working directory stable during use.
Wrapper configuration, external tools, SDKs and environment-dependent
version changes behind unchanged executable bytes cannot be inferred without
probing. Invalidate the hint when those inputs change.

Unlike the reference's best-effort probe, a failing or empty version,
a timeout (about 10 seconds), or more than 4096 bytes on either stream
disables identification. Callers can still build uncached. A record's
checksum detects corruption. Only trusted storage establishes provenance.
