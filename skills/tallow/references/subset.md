# The stage-0 subset (historical: what tallow0 accepted)

In: modules/imports/prelude; `fn`; `::` signatures with one definition (named params, block or `= expr` body); `struct`; sum `type` (with/without payloads); `extern fn|type|include`; top-level `let` constants; all scalar types, `str`, `?T`, `[T]`, `{str|i64: V}`, `own`/`borrow`; `let`/`var`/assignments; `if`/`while`/`for` (arrays, maps, strings, ranges, with index); `match` (statement or value, guards, nested patterns); `?`, `fail`, ok/err; `??`, `some`/`none`; interpolation with specs; method calls; constructors; array/map literals; `as`, `is`; `inline c`; `panic exit assert`.

Out (E0209 names the release): pattern clauses, clause guards, `where` (0.5); lambdas, `|>`, `_` partials, tuples, generics, `pure fn` (0.5); `iface`/`impl`, `@gtype`/`@prop`/`@signal`/`@specialize` (0.6); GIR imports, `.name` enum shorthand (0.3); `move` (0.4); `async`/`await` (0.7); `$(...)`, heredocs, `glob""`, `test` blocks (0.8); `inline lua|bash` (0.10).

Until 0.11.0 `src/compiler/` had to stay inside this subset because stage 1 was built by tallow0. tallow0 is retired and the rule is lifted: `src/compiler/` may now use whatever the checked-in `bootstrap/tallowc.c` compiles (see bootstrap.md).
