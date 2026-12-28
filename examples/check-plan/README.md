# Validate a plan before running it

Check a proposed execution order without running any steps. The input is a
nonempty JSON array. Each step has a unique, nonblank name with no surrounding
spaces and a list of prerequisite names. Each prerequisite must appear
earlier in the array. This also rules out self-dependencies and cycles.

Run from this directory with Rodeo v0.1.1.

```sh
rodeo rope --json main.rodeo
rodeo ride main.rodeo -- plan.json
```

[Expected stdout](expected.out) on exit 0

```text
valid plan: 3 steps, 3 prerequisites
```

The count includes every entry in each `needs` list. Both `test` and
`package` require `build`, so that prerequisite counts twice.

```sh
rodeo ride main.rodeo -- out-of-order.json
```

Moving `package` ahead of `test` exits 1 with
`error: package requires an earlier step named test` on stderr and empty stdout.
The checker stops at the first violation and never reorders the plan.
