# Rodeo security policy

## Report a concern privately

[Report a vulnerability to Rodeo’s maintainers](https://github.com/colesmcintosh/rodeo/security/advisories/new) through GitHub.
Keep sensitive details out of public issues, pull requests and comments.

Identify the affected component, version or commit, platform and potential impact.
Omit credentials, personal information and private project data.
Use public issues for ordinary bugs that have no security implications.

## What we review

Rodeo includes the compiler, CLI, runtime and the tools that build and distribute them.
Contributors and reviewers should check that changes preserve compiler correctness
and memory safety, justify new dependencies and permissions, and protect the
integrity of CI workflows, build artifacts and releases.

## Scope

This policy covers the Rodeo compiler, CLI, runtime, installer, release archives, and the GitHub Actions workflows that build and publish them.

## Supported versions

Security fixes land on `main` and in the latest tagged release. Older tags are not maintained.
