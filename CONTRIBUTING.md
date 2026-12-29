# Contributing to Rodeo

Humans and AI agents are welcome. We review every contribution by the same standard. Explain the problem, keep the change focused, and show how you checked it.

## Pick one problem

Search existing issues and pull requests for related work. Good first contributions include reducing a bug to a tiny program, correcting a command you tried, or adding a regression test for a confirmed bug.

To report a bug, include the Rodeo version or commit, OS and architecture, smallest input, exact command, expected result, and actual output or exit status. Replace private data and secrets with synthetic values.

## Check your change

Fork the repository, clone your fork, and start a branch from current upstream `main`. Run the relevant checks from the repository root.

- **Docs or examples** — Check links and run the commands you changed. For a Rodeo example, compare the output with the documented result and try a failing input where relevant. See [installation and platform setup](INSTALL.md).
- **C11 compiler** — With Make and a C11 toolchain, build and run the native suite.

  ```sh
  make -C compiler test
  ```

- **Rust compiler or CLI** — Follow the [source setup](INSTALL.md). Use stable Rust with Cargo, rustfmt and Clippy, plus the C toolchain and libcurl development files.

  ```sh
  cargo build --workspace --locked
  cargo fmt --all -- --check
  cargo clippy --workspace --all-targets --all-features -- -D warnings
  cargo test --workspace --all-targets
  ```

For a bug fix, include a regression case that fails before the fix and passes afterward. Run both suites when a change affects both implementations.

## Open a pull request

Review the full diff, including generated or AI-assisted changes. Leave out build artifacts, bulk generated diffs and unrelated formatting. Open one pull request per purpose against `main`. Link any related issue and report the commands you ran, their results, and anything you could not verify.
