# Single-lookup map updates

[optimizer_map.h](optimizer_map.h) matches the
[frozen map update guard](https://github.com/colesmcintosh/rodeo/blob/e7d86308cdbdfdaebd032302244830ae95ac5271/crates/rodeo/src/codegen.rs#L1098-L1151)
on the #118 expression AST. This pass is independent of the other optimizers.

Call `rdc_map_update` on a checked call before emitting any arguments. Pass
`helper_shadowed` from the emitter's current locals lookup for `rd_map_update`.
A miss clears the result and leaves ordinary call handling to the emitter.
On a match, all nodes and the operator token borrow the input tree. Emit the
map, outer key, eager default and right operand in that order, then use the
binary operation corresponding to `op->kind`. Keep the AST and tokens alive.
The matcher allocates nothing and has bounded work apart from name comparisons.

The receiver and key must each be repeated bare identifiers. The two calls
must have exactly two arguments each. The default may have effects even when
the key is present. The right operand must be a bare identifier, integer,
float or Boolean. Short-circuit operations, groups around a required atom,
and qualified `env.get_or` fall back. Revisit the qualified-name guard if
the builtin table gains another `get_or`. The reference ignores argument
labels and type arguments here, after semantic checking.

## Tests from the repository root

```sh
mkdir -p target/c11
flags="-std=c11 -O2 -Wall -Wextra -Wpedantic -Werror -Wshadow -Wconversion -UNDEBUG"
cc $flags -c compiler/optimizer_map.c -o target/c11/optimizer_map.o
nm -u target/c11/optimizer_map.o
cc $flags compiler/lexer.c compiler/expr.c compiler/tests/optimizer_map.c target/c11/optimizer_map.o -o target/c11/map-test
target/c11/map-test
```

The object should reference no allocator. For sanitizer testing replace
`-O2` with `-O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all`.
For optional Unix parity set `RODEO_REFERENCE` to a trusted executable built
from the linked revision and run

```sh
python3 compiler/tests/map_parity.py target/c11/map-test "$RODEO_REFERENCE"
```

The script reuses both #99 programs, captures generated C with a temporary
`CC` wrapper and private cache, checks helper choices and runs each binary.
It checks eager defaults, aliasing, collisions, division by zero and overflow.
Ordinary fallback C can evaluate function arguments in either order. The
effectful right-hand side fixture changes a different key to avoid assuming
a compiler-specific order.
