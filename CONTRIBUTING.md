# Contributing to Rodeo

Rodeo accepts small, focused changes. One concern per pull request.

## Setup

Install Rust 1.85 or later, a C11 compiler, and libcurl development files if you will run HTTP programs. See [INSTALL.md](INSTALL.md).

```sh
git clone https://github.com/colesmcintosh/rodeo.git
cd rodeo
cargo test --workspace --all-targets --locked
make -C compiler test
```

## Before you open a pull request

- Keep the change limited to the language, compiler, runtime, CLI, or documentation.
- Do not change syntax or semantics in a breaking way.
- Add or update tests that prove the change.
- Run:

```sh
cargo fmt --all -- --check
cargo clippy --workspace --all-targets --all-features --locked -- -D warnings
cargo test --workspace --all-targets --locked
```

- Report only commands you actually ran.

## Security

Report suspected vulnerabilities through [GitHub private vulnerability reporting](https://github.com/colesmcintosh/rodeo/security/advisories/new). Do not file them as public issues.

## License

By contributing, you agree that your work is licensed under the MIT license.
