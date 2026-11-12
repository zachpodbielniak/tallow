# Troubleshooting

All codes: `docs/reference/diagnostics.org`. Format `file:line:col: error[CODE]: message` + caret.

| Code | Usual cause | Fix |
|------|-------------|-----|
| E0101 | `//` comment or stray byte | use `/* */` |
| E0201 | missing `;`, `}` or `)` | read the "expected X, found Y"; only the first error matters |
| E0209 | a reserved construct this tallow does not implement yet (tuple in an array, fallible fn as a value, signal with a result, ...) | rewrite with a supported form; see docs/reference/diagnostics.org |
| E0301 | unknown name | typo, missing `import`, or the name lives in another module (`mod.name`) |
| E0303 | module not found | add `-I DIR`; file must be `a/b.tlw` for `import a.b` |
| E0305 | ambiguous | qualify: `mod.name` or `Type.Variant` |
| E0308 | unknown method | `x.m()` needs a function `typename_m`; arrays/maps have only builtin methods |
| E0401 | type mismatch | convert with `as`, `.dup()`, or fix the signature |
| E0406 | `[]`, `{}`, `none` without a type | annotate: `var xs: [str] = [];` |
| E0407 | assigning a `let` | use `var` |
| E0408 | `?T` used as `T` | `?? default`, `match some/none`, `.unwrap()` |
| E0410 | interpolating an optional/sum | handle `none` first; describe sums with a function |
| E0413 | missing return | add `return` on every path or end in an exhaustive `match`/`if-else` that returns |
| E0415/E0416 | `?` outside `! GError` / unhandled fallible call | add `! GError` to the caller, or `match ... { ok .., err .. }` |
| E0501 | non-exhaustive match | add the listed arms or `_` |
| E0505 | block arm without value | end the block with an expression (no `;`) or `return` |
| E0601 | borrowed into owned slot | `.dup()` |
| E0602 | returning a temporary from a borrow-returning fn | `-> own T` |
| E0603 | borrowing var given a temporary | `var s: own str = ...` |
| E0801 | bad `main` | `fn main()` / `fn main(args: [str]) -> int` (+ optional `! GError`) |
| E0901/E0902 | tallow.yaml is malformed / uses YAML outside the subset | fix the line shown; write anchors, `|` scalars and flow maps as block maps/lists or one quoted line |
| E0903/E0904 | unknown tallow.yaml key / wrong value | the message lists the valid keys; see `tallow manifest` for the resolved file |
| E0905 | `tallow build` with no FILE and no tallow.yaml | give the file, `cd` into the project, or `tallow new NAME` |

## Generated C problems

- **A warning or error from gcc in generated code** is a compiler bug (the contract is zero warnings). Reproduce with `tallow render --no-line f.tlw -o f.c && gcc -std=gnu89 -Wall -Wextra -Werror ...`, minimise to a `tests/corpus/run/` case, fix the emitter.
- **Errors inside `inline c`** point at the `.tlw` line through `#line`; render with `--no-line` to see the generated location instead.
- **Leaks / use-after-free:** build with `make DEBUG=1 SANITIZE=1` and run the program with `G_DEBUG=gc-friendly`; LeakSanitizer reports the allocation site in generated C. Most leaks are a borrow/own annotation mistake in an `extern` or `inline c` boundary.
- **`tallow: panic: index N out of range`**: an out-of-bounds `xs[i]` / `s[i]`; panics abort by design.
- **Nondeterministic output (fixpoint fails):** iterating a map to produce output; iterate `m.keys()` (sorted) instead.
- **Slow `make tests`:** most time is gcc compiling corpus programs; `build/release/tests/test-corpus -p /corpus/tallow/run` runs one slice (see testing.md for the env).
