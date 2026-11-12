# Changing the compiler

## Where things live

| Pass | File |
|------|------|
| helpers | `src/compiler/tallowc/util.tlw` |
| tokens | `src/compiler/tallowc/lexer.tlw` |
| syntax tree | `src/compiler/tallowc/ast.tlw` |
| parser | `src/compiler/tallowc/parser.tlw` |
| compiler state, type table, lookup, loading | `src/compiler/tallowc/types.tlw` |
| names, types, modes, flow, exhaustiveness | `src/compiler/tallowc/check.tlw` |
| C emission | `src/compiler/tallowc/emit.tlw` |
| GIR in/out | `src/compiler/tallowc/gir.tlw`, `xml.tlw` |
| fmt, lsp (+ JSON) | `fmt.tlw`, `lsp.tlw`, `json.tlw` |
| dap (DAP over gdb/MI), `-g` line marks | `dap.tlw`; `line_mark` in `emit.tlw`, turned into `#line` by `reindent`; printers `src/gdb/tallow_gdb.py` |
| tallow.yaml projects (reader, schema, `new`, `list-packages`) | `yaml.tlw`, `manifest.tlw`, project commands at the end of `main.tlw` |
| diagnostic table | `src/compiler/tallowc/diag.tlw` |
| driver | `src/compiler/tallowc/main.tlw` |

Stage 1 is gcc on `bootstrap/tallowc.c`, so `src/compiler/` may use only what that checked-in compiler supports; to use a new construct in `src/compiler/`, land it, `make regen-bootstrap`, then use it (bootstrap.md). Types/symbols/items are integer ids into tables on `Compiler` (item id = module * 65536 + index).

Key ideas: whole-program compilation (root + imports + prelude in one C file); every expression gets a type and a *mode* (owned / own-local / borrowed / literal / value); the emitter turns expressions into C plus "pre-statements" and wraps statements that need temporaries in their own C block so owned temporaries die with the statement; output is re-indented at the end.

Purity: functions in `src/compiler/` and `std/` are `pure fn` (or `pure name ::`) wherever the checker accepts them; write new ones `pure` and drop it only when E0608 says so. Effects (diagnostics, I/O, changes to `Compiler`) stay in as few functions as possible at the edges of a pass. `pure` does not change the C.

## Adding a construct (one commit)

1. Lowering row in `docs/reference/lowering.org` naming a golden case.
2. Grammar (`docs/reference/grammar.org`) + parser.
3. Checker; new diagnostics get a code in `diag.tlw` + `docs/reference/diagnostics.org` + a test (`errors/` or `tests/test-check.c`).
4. Emitter: exactly the C in the row; deterministic.
5. Tests: `tests/corpus/lowering/NAME.tlw` (+ `TLW_UPDATE_GOLDEN=1 make tests`, review), a `run/` or `leaks/` case, an `errors/` case per diagnostic, unit tests where useful.
6. Docs: `docs/language/*.org` (+ getting-started if beginners see it).
7. This skill: the matching `references/*.md`.
8. `make tests` (+ `make bootstrap-check`); bump per releasing.md.

## Adding a runtime function

Declare with GTK-Doc/GIR annotations in `src/runtime/tlw-*.h`, implement in the `.c`, test in `tests/runtime/test-runtime.c`, bind it in `std/tallow/prelude.tlw` with `extern fn`, document in `docs/reference/runtime.org` and `stdlib.org`.
