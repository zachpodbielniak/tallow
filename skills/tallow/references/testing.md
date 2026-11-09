# Testing

`make tests` (hermetic, zero warnings, required before tags) runs:
- GTest units: `tests/stage0/test-{lexer,parser,check}.c`, `tests/runtime/test-runtime.c`.
- `tests/test-corpus.c`: every case through every built compiler (`/corpus/<compiler>/<kind>/<name>`).
- `tests/test-robustness.c`: seeded mutants of every corpus file must not crash/hang and must produce diagnostics when rejected (`TLW_ROBUST_ITERS`, `--seed`).
- `tests/support/check-lowering.sh` (every lowering row names an existing golden and vice versa), `check-diagnostics.sh` (code table ⇔ docs; every emitted code tested), `org-snippets.sh` (`#+begin_src tallow :tangle check|run` blocks in docs check with both compilers; `:tangle tallow` with tallow only), `check-fmt.sh` (fmt idempotent, same C, compiler/ and std/ formatted — run `tallow fmt -w` on what you edit), `check-skill.sh` (this skill: frontmatter, links, sizes, install round trip), `shellcheck`.
- `make bootstrap-check` (0.2.0+).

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
First-line comment `@needs tallow` skips tallow0, `@needs tallow0` skips tallow; `@needs gtk` needs `TLW_TEST_GTK=1`.

Goldens: `TLW_UPDATE_GOLDEN=1 make tests`, then review the diff. One slice: `TLW_TALLOW0=$PWD/build/release/tallow0 build/release/tests/test-corpus -p /corpus/tallow0/run` (the make target sets the generated-C flag variables; prefer `make tests`).
Long runs: `make DEBUG=1 SANITIZE=1 tests`, `make fuzz` (AFL++), `make coverage` (lcov), `make test-valgrind`.
Every fix needs a regression test that fails before it.
