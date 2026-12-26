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
| E0408 | `?T` used as `T` | `?? default`, `match some/none`, `.expect("why")` |
| E0410 | interpolating an optional/sum | handle `none` first; describe sums with a function |
| E0413 | missing return | add `return` on every path or end in an exhaustive `match`/`if-else` that returns |
| E0415/E0416 | `?` outside `! GError` / unhandled fallible call | add `! GError` to the caller, or `match ... { ok .., err .. }` |
| E0501 | non-exhaustive match | add the listed arms or `_` |
| E0505 | block arm without value | end the block with an expression (no `;`) or `return` |
| E0601 | borrowed into owned slot | `.dup()` (str), `.ref()` (GObject); struct/sum/collection: move an owned one or rebuild from copies |
| E0602 | returning a temporary (or, 0.17, a borrow of a local / `own` param, e.g. `names[i]` of a local array) from a borrow-returning fn | `-> own T` and `.dup()` |
| E0210 | nested > 256 levels, or > 1000 chained operations (0.42) | split with functions / variables |
| E0603 | borrowing var given a temporary; (0.42) any borrow of a temporary used after its statement (`mk().name`, `f().last()`, `id(mk().name)`, `last = p` in a loop over `s.split(..)`); a lambda capturing a value that holds borrows | `var s: own str = ...`; bind the temporary with `let` first; capture copies |
| E0608 | effect in a `pure fn` (impure call, plain `fn` value call, change to a borrowed param or a pure lambda's capture) | drop the effect, take the param `own` (0.17), give the value a `pure fn` type, or drop `pure` |
| E0612 | plain `fn` where `pure fn` is expected, or passed from pure code to a pure fn's `fn` param | pass a pure named fn or a lambda; mark the function `pure` |
| E0613 | value changed (assign, `remove`, `clear`, a call that may) while a borrow of it is still used; (0.43) "the receiver of this call": an argument may free it | for a receiver, compute the argument in a `let` first (0.44: the same for "the target of this assignment" and its value; 0.45: for "another operand of this expression"); else use the borrow first, `.dup()` it, or move the change after the last use |
| E0614 | value moved while borrowed | use or copy what you need before the move |
| E0615 | owner freed at block end while borrowed; borrow of a local stored into a param's `borrow` slot | declare the owner where it lives long enough; store an owned copy |
| E0616 | collection changed inside a `for` over it (also via a call) | apply changes after the loop, or loop by index (`while i < xs.len()`) |
| E0617 | same value passed to a param the callee changes and one it reads | pass `.dup()` of one argument |
| E0618 | borrowed result, several possible source params | `-> borrow(a, b) T` (or `name :: .. -> borrow(a) R`) |
| E0619 | returns a borrow of a param not named by `borrow(...)` | add it, or return an owned copy |
| E0620 | `unsafe fn` used outside `unsafe { }` / `unsafe fn` | wrap the call in `unsafe { }` |
| E1001 / E1004 | unknown capability / wrong argument in `uses` | names: `fs fs.read fs.write net net.connect net.bind exec env ffi gui none`; paths for fs/exec, port numbers for net |
| E1002 | a fn reaches a capability its grant lacks (notes show the call chain) | add it to the module's `uses` (or the fn's clause), or move the effect out; `tallow check --caps` lists needs |
| E1003 | fn `uses` clause wider than the module's | add the capability to the module's `uses` first |
| E1005 | `uses sandbox(deferred)` but a path of main returns/finishes without `sandbox_apply()` / `sandbox_apply_within(..)` / `sandbox_decline(..)` | call one directly in main on every path (both if branches); constant `return`s nested in if/match are exempt |
| E1006 | `sandbox(deferred)` outside main's module / main's clause | move it to the module that defines main |
| E1101 / E1102 | units differ (0.30): `knots + psi`, `f64<m>` passed where `f64<s>` goes, a plain `5.0` where `f64<m>` goes | write literals with units (`5.0<m>`, `0.0<m>` in comparisons); convert with `.to<U>()` between scaled units (0.35) or a function, never a cast |
| E1105 / E1106 | unit value into a C/GIR `f64` / `as` from one unit to another | strip in the open: `sqrt(x as f64)`; `as` only adds or strips a unit |
| E1107 / E1108 | `**` with a non-literal exponent, bitwise ops on units / `x *= y` with a unit-carrying `y` | `x ** 2` (integer literal, 0.35), multiply, or strip with `as`; compute into a new variable |
| E1103 / E1109 / E1110 | unknown unit / bad unit syntax (`1000*m`, `m^0`) / alias cycle | `unit x;` or `import tallow.units;`; units are names, `1`, `* / ( ) ^int` |
| E1114 / E1115 / E1116 | `.to<U>()` (0.35) across dimensions / integer by a non-whole factor (`1500<m>.to<km>()`) / bad scale factor (`0 * m`, overflow) | `.to` only rescales one dimension; convert floats then round; factors are positive exact ratios |
| E1111 / E1112 / E1113 | unit variable (0.35) used as a type / not decided by the arguments (`fn zero<u>() -> f64<u>`, `f64<a*b>`) / fractional exponent (`u^2` vs `m^3`) | keep `u` inside units (`f64<u>`); give each variable a parameter where it stands alone |
| E1501 | a unit exponent past ±1000000 (`m^4294967296`, nested powers, aliases) | write the exponents the unit means |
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
- **`tallow: sandbox: ...` warnings / `Permission denied` at run time (0.18):** the program declares capabilities and `main` applied them. A path outside the grant (and the baseline: /usr, /lib*, /proc/self, /dev/null, ...) is EACCES even from inline C; `execve` without `exec` and inet sockets without `net` are EACCES. Widen the `uses` path, or run with `TLW_CAPS_DEBUG=1` to see the rules. "no Landlock" means the kernel lacks it (check `/sys/kernel/security/lsm`); the program still runs.
- **Slow `make tests`:** most time is gcc compiling corpus programs; `build/release/tests/test-corpus -p /corpus/tallow/run` runs one slice (see testing.md for the env).
