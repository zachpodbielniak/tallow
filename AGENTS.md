# tallow — notes for coding agents

TALLOW: **Tallow Ain't Like Lame Obsolete Wrappers.** A procedural language that renders down to gnu89 C on GLib/GObject, with GIR as its module system and ownership in the type system. The compiler `tallow` / `tallowc` is written in Tallow (`src/compiler/`), builds from its own checked-in generated C (`bootstrap/tallowc.c`) and self-hosts to a byte-identical fixpoint. (The stage-0 C compiler `tallow0` was retired in v0.11.0; it lives in git history and the `v0.10.0` tag.) Generated programs link `libtallow-rt` (`src/runtime/`). The standard library is Tallow under `std/`. Docs are org-mode in `docs/`; start at `docs/index.org`. The `/tallow` skill in `skills/tallow/` documents using, building and extending the language.

## Build

```bash
make -j8                       # runtime, stage1 (gcc on bootstrap/), stage2 -> build/release/tallow
make tests                     # hermetic suite: unit, corpus, diagnostics, skill (must pass)
make DEBUG=1 SANITIZE=1 tests  # ASan/UBSan, leak-checked corpus
make bootstrap-check           # stage2 and stage3 C byte-identical
make regen-bootstrap           # verified stage3 C -> bootstrap/tallowc.c
make GIR=1 gir                 # TallowRt and Tallow GIRs + typelibs
make examples                  # build examples/, run the headless ones
make list-packages             # Fedora packages
make install-skills            # install /tallow (SKILLS_LINK=1 to symlink)
```

## Code Style

- C standard `-std=gnu89`, gcc only. Zero warnings in the runtime, the tests **and every piece of generated C** (tests compile generated C with `-Werror`). Fix code, never flags.
- Comments `/* */` only. TAB indentation (4-column width). `snake_case` functions/variables, `PascalCase` types, `UPPER_CASE` macros. Tallow sources follow the same naming.
- `g_autoptr()` / `g_autofree` / `g_steal_pointer()`; GTK-Doc/GIR annotations on public API; SPDX `AGPL-3.0-or-later` headers on every file.
- Runtime: include only `<tallow-rt.h>`; individual headers have `TALLOW_RT_INSIDE` guards.
- Tallow code (`src/compiler/`, `std/`) is `pure` wherever the checker accepts it: new functions start `pure fn` and drop it only on E0608; keep effects at the edges of a pass.

## Key Files

- `src/compiler/tallowc/` — the compiler in Tallow: `util`, `diag` (the code table), `lexer`, `ast`, `parser`, `types`, `check`, `measure` (the names W1702 reads), `risk` (`--unsafe-report`), `emit`, `xml`, `gir`, `fmt`, `json`, `lsp`, `pos` (LSP positions, units `byte`/`utf16`), `dap` (debug adapter over gdb/MI, 0.19), `yaml` and `manifest` (tallow.yaml), `main`
- `src/compiler/libtallow/` — libtallow-1.0, the compiler as a GObject library, written in Tallow (0.27): `lib.tlw` (`TallowCompiler`, `TallowModule`, load/reload/watch; GIR `Tallow-1.0`), `compile.tlw`, `load.tlw`, `native.tlw` (the C edge); loads programs via libgccjit or gcc. `src/libtallow/`: the generated, tracked API header `tallow-api.h` (`--public-header`; the build refreshes it), the include-only `tallow.h` / `tallow-compiler.h` / `tallow-module.h`, the export map
- `src/watch/tallow-watch.tlw` — the `tallow run --watch` host, a Tallow program on libtallow's GIR
- `src/compiler/suet/` — suet, the bytecode VM, in Tallow; `api.tlw` is libtallow-suet-1.0 itself (0.28: `TallowSuet`, the refcounted boxed `TallowSuetValue`, a top-level `inline c` block for the C-signature edge), `host.tlw` the host table, `rt.tlw` arithmetic/formatting/terminal. `src/libtallow-suet/`: `tallow-suet.h`, the generated, tracked `tallow-suet-api.h`, the hand-written `tallow-suet-abi.h`, the tests' `tallow-suet-private.h`, the export map. `src/suet/`: the C left (libffi, libgirepository, GObject properties, the dispatch table)
- `bootstrap/tallowc.c` — generated C of the compiler; stage 1 is built from it with gcc. Never hand-edit; `make regen-bootstrap`
- `src/runtime/` — libtallow-rt (`tallow-rt.h` umbrella); `src/gdb/tallow_gdb.py` — the gdb pretty-printers (embedded in the runtime's `.debug_gdb_scripts`; the one Python file)
- `std/tallow/` — prelude and standard modules
- `tests/` — GTest units (`runtime/`, `libtallow/`, `test-check.c`, `test-cli.c`, `test-corpus.c`, `test-debug.c`, `test-robustness.c`), `tests/corpus/{lowering,run,errors,leaks,gir,explain,fmt,verify,manifest}`, `tests/support/*.sh`
- `examples/` — complete programs across GObject libraries; `make examples` (and `make tests`) builds all and runs the headless ones against `expected.out` (`TLW_UPDATE_GOLDEN=1` rewrites them)
- `docs/reference/lowering.org` — **the contract**: every construct and the C it becomes
- `config.mk` / `rules.mk` / `Makefile` — build

## Rules

- **The lowering table is the contract.** A new construct lands in one commit with: its row in `docs/reference/lowering.org`, a `tests/corpus/lowering/` golden, a `run/` or `errors/` case, and the matching `skills/tallow/references/` update.
- **Bootstrap rule:** `src/compiler/` may use any construct the checked-in `bootstrap/tallowc.c` compiles. To use a new construct in `src/compiler/`, land it first, run `make regen-bootstrap` and commit `bootstrap/`, then use it. Regenerate `bootstrap/` before tagging a release whose compiler output changed (the subset rule that tied `src/compiler/` to tallow0 was lifted in v0.11.0).
- **Fixpoint (from v0.2.0):** `make bootstrap-check` must pass before any tag.
- **Safe by default, risk by name** (`docs/language/safety.org`): in every new feature the short form is the safe one, and the risky form has a name of its own that a search finds. A new named risk is recorded with `note_risk()` so `tallow check --unsafe-report` lists it, and joins the table in `safety.org`; a gap that stays goes into its "still open" list. Parse functions in `std/` refuse, never repair, with one `@gerror` code per fault.
- New diagnostics get a stable code in `src/compiler/tallowc/diag.tlw` plus an entry in `docs/reference/diagnostics.org`; `tests/support/check-diagnostics.sh` compares them and requires a test for every emitted code (`tests/corpus/errors/` or `tests/test-check.c`). Warnings are `W` codes through `diag_warn()`; strict mode makes each an error.
- Goldens regenerate only with `TLW_UPDATE_GOLDEN=1 make tests`; review the diff in the commit.
- Every bug fix lands with a regression case (corpus or unit) that fails before the fix.
- Behaviour changes come with tests, the matching `docs/**/*.org` update and the skill update in the same commit.

## Workflow

- Work happens in a git worktree under `trees/<name>` on its own branch (`git worktree add trees/<name> -b <branch> master`), never in the main checkout.
- Commits follow Conventional Commits (`feat(scope): ...`, `fix`, `docs`, `test`, `refactor`, ...). Do not push unless asked, except that a version bump is always pushed with its tag (see Versioning).
- Never mutate the host system to get a package: report the Fedora package name instead and add it to `docs/development/building.org`.

## Versioning

The version lives in `config.mk` (`VERSION_MAJOR`, `VERSION_MINOR`, `VERSION_MICRO`) and every release on master carries an annotated tag `v<MAJOR>.<MINOR>.<MICRO>` (e.g. `v0.1.0`) on the commit that sets it. `v0.0.1` is the initial scaffold.

- **Micro** (+1): every change landing on master that changes what is built: bug fixes, patches, small features, options, polish (`fix`, `perf`, small `feat`, `refactor`). Changes that touch only docs, tests or tooling (`docs`, `test`, `ci`, `chore`) do not bump; they ride with the next release.
- **Minor** (+1, micro back to 0): a major feature: a new subsystem, a milestone, or anything that breaks compatibility with earlier versions (language syntax or semantics, the lowering contract, CLI flags or output, runtime ABI, GIR API).
- **Major**: never bumped without asking the user first.
- **Compatibility:** while on 0.x, a minor may break existing code (syntax, semantics, CLI, ABI, GIR API). From 1.0, anything written for 1.x must keep building and behaving the same on every later 1.y (additions only, no new rejections of accepted code); only 2.0 may break it.
- `API_VERSION` (the `tallow-rt-1.0` pkg-config name / GIR namespace version) and the shared-library soname are separate and not changed by these bumps.

One bump per landing, the highest kind it contains: an integration that merges several branches bumps once (minor if any is a major feature, else micro).

- **Every landing is released at once.** Each landing on master that changes the build bumps micro (or minor), is tagged and pushed immediately; nothing that changes the build waits on master untagged for a later release.
- **Milestones set the minor.** `docs/roadmap.org` assigns versions to milestones (tallow0 = 0.1.0, self-host = 0.2.0, ...). A milestone's completion bumps the minor to the version the roadmap gives it, micro back to 0. Branches merged before the milestone completes are micros of the previous minor. Tag the milestone right after `make clean all`, `make tests`, `make bootstrap-check` (from 0.2.0) and `make GIR=1 gir` pass with zero warnings; long opt-in suites (`make DEBUG=1 SANITIZE=1 tests`, `make fuzz`, `make coverage`) run afterwards, and every fix they need lands as its own tagged and pushed micro.
- **Merging a branch** (the usual case): bump in the merge commit itself, so the tag marks the merge and the branch never carries a version:

  ```bash
  git merge --no-ff --no-commit feat/x     # resolve conflicts if any
  $EDITOR config.mk                        # bump VERSION_MINOR or VERSION_MICRO
  make clean all && make tests             # the targets the change needs
  git commit                               # merge message names the new version
  git tag -a v0.2.0 -m 'v0.2.0'
  git push origin master v0.2.0
  ```

  Fast-forward merges have no commit to hold the bump; use `--no-ff`. A merge that lands only docs/tests may fast-forward and is not tagged.
- **Working directly on master**: bump `config.mk` in the change's own commit (or, for a run of commits, in the last one), then tag that commit and push it with the tag.
- Tag only a commit whose `config.mk` matches the tag, after its build and tests pass; never move or delete a pushed tag; a broken release is fixed by the next micro.
