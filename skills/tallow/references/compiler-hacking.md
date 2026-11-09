# Changing the compiler

## Where things live

| Pass | tallow0 (C) | tallow (Tallow) |
|------|-------------|-----------------|
| helpers | `stage0/tlw0-common.c` | `compiler/tallowc/util.tlw` |
| tokens | `stage0/tlw0-lexer.c` | `compiler/tallowc/lexer.tlw` |
| syntax tree | `stage0/tlw0-ast.h` | `compiler/tallowc/ast.tlw` |
| parser | `stage0/tlw0-parser.c` | `compiler/tallowc/parser.tlw` |
| compiler state, type table, lookup, loading | `stage0/tlw0-check.c` | `compiler/tallowc/types.tlw` |
| names, types, modes, exhaustiveness | `stage0/tlw0-check.c` | `compiler/tallowc/check.tlw` |
| C emission | `stage0/tlw0-emit.c` | `compiler/tallowc/emit.tlw` |
| diagnostic table | `stage0/tlw0-common.c` | `compiler/tallowc/diag.tlw` |
| driver | `stage0/main.c` | `compiler/tallowc/main.tlw` |

Both compilers render identical C for the same input (apart from the header line); a change to one is mirrored in the other until tallow0 retires at 0.11.0. In tallowc, types/symbols/items are integer ids into tables on `Compiler` (item id = module * 65536 + index).

Key ideas: whole-program compilation (root + imports + prelude in one C file); every expression gets a type and a *mode* (owned / own-local / borrowed / literal / value); the emitter turns expressions into C plus "pre-statements" and wraps statements that need temporaries in their own C block so owned temporaries die with the statement; output is re-indented at the end.

## Adding a construct (one commit)

1. Lowering row in `docs/reference/lowering.org` naming a golden case.
2. Grammar (`docs/reference/grammar.org`) + parser. Outside the subset? tallow0 must reject it with E0209 naming the release; implement only in `compiler/`.
3. Checker; new diagnostics get a code in both tables + `docs/reference/diagnostics.org`.
4. Emitter: exactly the C in the row; deterministic.
5. Tests: `tests/corpus/lowering/NAME.tlw` (+ `TLW_UPDATE_GOLDEN=1 make tests`, review), a `run/` or `leaks/` case, an `errors/` case per diagnostic, unit tests where useful.
6. Docs: `docs/language/*.org` (+ getting-started if beginners see it).
7. This skill: the matching `references/*.md`.
8. `make tests` (+ `make bootstrap-check`); bump per releasing.md.

## Adding a runtime function

Declare with GTK-Doc/GIR annotations in `runtime/tlw-*.h`, implement in the `.c`, test in `tests/runtime/test-runtime.c`, bind it in `std/tallow/prelude.tlw` with `extern fn`, document in `docs/reference/runtime.org` and `stdlib.org`.
