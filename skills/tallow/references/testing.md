# Testing

`make tests` (hermetic, zero warnings, required before tags) runs:
- GTest units: `tests/test-check.c` (small programs through `tallow check`; one case per lexer/parser/checker code not in `errors/`), `tests/test-cli.c`, `tests/test-debug.c` (`-g`, gdb printers vs `tests/debug/printers.out`, a scripted `tallow dap` session; skipped without gdb), `tests/runtime/test-runtime.c`, `tests/libtallow/test-libtallow.c` (libtallow, both backends, GIR embedding).
- `tests/test-corpus.c`: every case through `tallow` (`/corpus/tallow/<kind>/<name>`).
- `tests/test-robustness.c`: seeded mutants of every corpus file through `tallow check`: exit 0 or 1 only (no crash/hang), a diagnostic when rejected (`TLW_ROBUST_ITERS`, `--seed`).
- `tests/support/check-lowering.sh` (every lowering row names an existing golden and vice versa), `check-diagnostics.sh` (code table ⇔ docs; every emitted code tested), `org-snippets.sh` (`#+begin_src tallow :tangle check|run` blocks in docs (and `:tangle tallow`) pass `tallow check`), `check-fmt.sh` (fmt idempotent, same C, compiler/ and std/ formatted — run `tallow fmt -w` on what you edit), `check-skill.sh` (this skill: frontmatter, links, sizes, install round trip), `shellcheck`.
- `tests/support/check-examples.sh` (`make examples`): every `examples/NAME/NAME.tlw` builds; headless ones run with `test.args`/`test.stdin` against `expected.out`; `test.display` = build only; `test.needs` = pkg-config modules (`@lua`), missing → skip.
- `make bootstrap-check`.

Corpus layout:
| Dir | Files | Check |
|-----|-------|-------|
| `run/` | `N.tlw N.out [N.exit N.args N.stdin N.stderr]` | render, gcc -Werror, run, compare |
| `leaks/` | same | + LeakSanitizer under SANITIZE=1 |
| `errors/` | `N.tlw N.err` (or `N.<compiler>.err`) | rejected with exactly that stderr |
| `lowering/` | `N.tlw N.<compiler>.c [N.out]` | C equals golden, compiles, runs |
| `gir/` | `N.tlw [N.pkgs N.out N.consumer.c]` | compiles vs packages; `.consumer.c` = library case (-H, --gir, g-ir-compiler, C consumer) |
| `explain/` | `N.tlw N.args N.out` | `tallow explain` output equals golden |
| `fmt/` | `N.tlw N.out` | `tallow fmt` output equals golden |
| `verify/` | `N.tlw N.out [N.args N.exit]` | `tallow verify` report equals golden; skipped without z3/cvc5 (0.15) |
| `fuzz/` | `N.tlw N.out [N.args N.exit]` | `tallow fuzz` report equals golden; `N.args` fixes `--seed` (0.31). Crash/timeout/project cases are in `tests/test-cli.c` (`/cli/tallow/fuzz`), which also runs `tallow test std/tallow/fuzz.tlw` (the pure generator/shrinker's test blocks) |
| `manifest/` | `N.yaml` + `N.out` or `N.err` | `tallow manifest N.yaml` prints the resolved tallow.yaml, or fails with exactly `N.err` (0.20) |
`N.flags` (run/leaks/lowering/gir): extra render options, one per line (e.g. `--reloadable`, 0.21).
First-line comment `@needs gtk` needs `TLW_TEST_GTK=1`; `@needs gmp` needs a runtime with tallow.num (`TLW_HAVE_GMP=1`, set by make) (`@needs tallow` on old cases is a no-op).

Property tests (0.15): `prop "title" (n: i64, xs: [i64], s: str, b: bool) { assert(..); }` — run by `tallow test` 100× (`TLW_PROP_RUNS`) with growing random values, failures shrunk (toward 0 / shorter / 'a') and reported with `TLW_PROP_SEED=N` to replay. Params: ints (in range), bool, f64/f32, str, `[i64]`, `[str]` (else E0209). Runtime: `tlw_prop_run` + per-prop `TlwPropSpec[]` and thunk.

Goldens: `TLW_UPDATE_GOLDEN=1 make tests`, then review the diff. One slice: `(cd tests && TLW_TALLOW=$PWD/../build/release/tallow ../build/release/tests/test-corpus -p /corpus/tallow/run)` (the make target sets the generated-C flag variables; prefer `make tests`).
Tallow's own contracts (0.35.1, docs/development/testing.org#self): `make test-self` (test blocks of `tests/fuzz/*.tlw`) and `make fuzz-self` (`tests/support/fuzz-self.sh`: `tallow fuzz --seed 20261114 --runs 200 -I src/compiler --std std` over contracted modules (0.35.2: + util, tallow.list, all of tallow.fuzz) + `tests/fuzz/` property files; `FUZZ_SELF_SEED=random`, `FUZZ_SELF_RUNS=N`) run in `make tests`; `make verify-self` (z3/cvc5) proves math/util/pos/bc and tallow.fuzz (0.35.2: without `--no-overflow`, its wraps use `M.wrap_u64`/`wrapping_*_u64`). New contracts in `src/compiler/`/`std/`: O(1) on hot paths (lexer per byte, checker per node), round trips/laws/table invariants, expensive or constructed-input properties go in a `tests/fuzz/` file; release build keeps `TLW_CONTRACTS` on (~1-2% self-render).
Long runs: `make DEBUG=1 SANITIZE=1 tests`, `make fuzz` (AFL++), `make coverage` (lcov), `make test-valgrind`.
Every fix needs a regression test that fails before it.
