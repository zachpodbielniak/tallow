---
name: tallow
description: >
  Write, compile, run, test and debug Tallow (.tlw) programs, and build, test,
  extend or release the Tallow compiler (tallow/tallowc), libtallow-rt and libtallow:
  syntax, ownership, lowering to C, GIR, diagnostics, bootstrap, embedding. Use for "tallow" or .tlw.
---

# Skill: Tallow

Tallow — **Tallow Ain't Like Lame Obsolete Wrappers** — is a procedural language that renders down to readable gnu89 C on GLib/GObject. Programs are `.tlw` files; the compiler writes the C you would have written by hand (g_autoptr ownership, GError propagation, tagged unions, GLib containers) and `gcc` builds it against `libtallow-rt`. The compiler, `tallow`/`tallowc`, is written in Tallow and builds from its own checked-in C (`bootstrap/tallowc.c`); the stage-0 C compiler `tallow0` was retired in 0.11.0. This skill is the one place to learn how to use, write, build, test and extend it.

## When to Use

- The user mentions Tallow, `.tlw` files, `tallow`, `tallowc`, `libtallow-rt`, `libtallow` / `TallowCompiler` (embedding), "render to C", or asks to write something "in tallow".
- Writing or fixing a Tallow program, script, library module or test.
- Explaining what C a construct becomes, or why the compiler rejected something (`error[E0xxx]`).
- Building, testing, installing or releasing the tallow source tree; adding a language construct; working on the bootstrap.
- Debugging generated C (warnings, leaks, crashes) or GIR imports.

## Prerequisites

- For writing and running programs: `tallow` on `PATH`, or a source tree built with `make` (binaries in `build/release/`), plus `gcc` and `pkg-config tallow-rt-1.0`.
- For building the tree: Fedora packages from `make list-packages` (core: `gcc make pkgconf-pkg-config glib2-devel kernel-headers ShellCheck`). Never install host packages without asking; report package names.
- The repository's `AGENTS.md` and `docs/` (org-mode) are authoritative when present.

## Instructions

### 1. Find out what is available

```bash
command -v tallow && tallow --version    # installed?
make -C ~/source/projects/tallow show-config      # or a source tree
```
Which features work depends on the version (see the roadmap table in [references/language.md](references/language.md)).

### 2. Write Tallow — read the reference for the area

| Task | Read |
|------|------|
| Syntax, types, bindings, functions, modules, strings, collections | [references/language.md](references/language.md) |
| `own`/`borrow`, moves, `.dup()`, temporaries, borrows and lifetimes, `unsafe`, E06xx | [references/ownership.md](references/ownership.md) |
| `! GError`, `?`, `fail`, `ok`/`err` | [references/errors.md](references/errors.md) |
| Sum types, `match`, patterns, exhaustiveness | [references/language.md](references/language.md#sum-types-and-match) |
| What C a construct becomes | [references/lowering.md](references/lowering.md) |
| GIR imports and `.gir` output (0.3), `@gtype` (0.6) | [references/gir.md](references/gir.md) |
| Units of measure: `unit m;`, `f64<m/s>`, `5.0<m>`, `tallow.units`, E11xx (0.30) | [references/units.md](references/units.md) |
| Value modules: `tallow.time`, `tallow.encoding`, `tallow.crypto`, `tallow.json`, `tallow.uri`, `tallow.email`, `tallow.money` (0.40) | [references/std.md](references/std.md) |
| Safety features (0.40): newtypes `newtype Email = str;`, `Email(x)`, `.raw()`; `@private` constructors; `@secret`; `.expect`, overflow, strict mode, `--unsafe-report` | [references/safety.md](references/safety.md) |
| Lambdas, captures, pipelines (0.5) | [references/closures.md](references/closures.md) |
| `pure fn`, pure function types `pure fn(a) -> b`, `own` params in pure code (0.5, 0.17) | [references/language.md](references/language.md#pure-functions-tallow-05-017) |
| `async`/`await` (0.7), `$(...)`, globs, heredocs, scripts, `test` blocks (0.8) | [references/async-bash-scripts.md](references/async-bash-scripts.md) |
| `inline c` / `lua` / `bash` | [references/inline.md](references/inline.md) |
| Contracts as tests: `tallow fuzz` (requires-guided generation, shrinking, `--seed`, `--unproven`, `--tap`), the `tallow.fuzz` core (0.31) | [references/cli.md](references/cli.md) and [references/language.md](references/language.md) |
| Capabilities: `uses fs/net/exec/env`, the sandbox, `sandbox(deferred)` + `sandbox_apply()`, `check --caps` (0.18, 0.24) | [references/language.md](references/language.md#capabilities-tallow-018) |
| Debugging: `build -g`, gdb pretty-printers, `tallow dap` / Emacs dape (0.19; restart, setVariable, completions, loadedSources 0.33); time travel on suet (`"backend": "suet"`, stepBack, reverseContinue, post-mortem `"replay"`, 0.32); Emacs `tallow-mode` / `ob-tallow` (0.33) | [references/debugging.md](references/debugging.md) |
| Projects: `tallow.yaml`, `tallow new`, `tallow build`/`run`/`test` without a file, `list-packages` (0.20) | [references/cli.md](references/cli.md#projects-tallowyaml-020) |
| Editor support: `tallow lsp` (completion, navigation, rename, semantic tokens, quick fixes), eglot / Neovim setup, include dirs (0.26) | [references/cli.md](references/cli.md#language-server-026) |
| Hot reload: `--reloadable`, `tallow run --watch`, `TallowModule` reload/watch (0.21); `@state` / `@migrate` (0.29, references/language.md) | [references/embedding.md](references/embedding.md) and [references/cli.md](references/cli.md) |
| Embedding the compiler in a host (libtallow, `TallowCompiler`, load + run in process) | [references/embedding.md](references/embedding.md) |
| Running without gcc: the suet bytecode VM, `--backend=suet`, `tallow repl`, `--record`/`--replay` traces (0.32), the sandbox, libtallow-suet; plugin hosts (host modules and functions, `tallow_suet_call`, `TallowSuetValue`, 0.23; calls in slices with `tallow_suet_begin_call` / `tallow_suet_task_resume` and blocking host functions with `tallow_suet_host_yield`, 0.38) in [references/embedding.md](references/embedding.md) | [references/suet.md](references/suet.md) |
| What tallow0 accepted (historical) | [references/subset.md](references/subset.md) |

For complete, tested programs against real libraries (GTK 4, libadwaita, GIO, libsoup, json-glib, GStreamer, GObject classes, Lua, scripts) read `examples/` in the tallow tree; `examples/README.org` lists them and the GIR gaps they work around.

Start new files from [templates/](templates/): `hello.tlw.template`, `module.tlw.template`, `script.tlw.template`, `gtk-app.tlw.template`, `Makefile.template` for a project built from `.tlw` sources, and `corpus-case.tlw.template` for a new test-corpus case.

Core rules that prevent most errors:
- `let` is immutable, `var` mutable; every binding is initialised; no ternary — `match` is an expression.
- Pointer params/results **borrow** unless written `own`; fields and container elements **own**. Copy borrowed strings with `.dup()`.
- `?T` must be handled (`??`, `match some/none`, `.expect("why")`, `== none`) before use. A plain `T` goes into any `?T` slot as an implicit `some` (`fn f(n: i64) -> ?i64 { return n; }`); no top-level constant of a scalar `?T` (E0401).
- A `! GError` call needs `?` (inside a `! GError` function) or `match f() { ok v => .., err e => .. }`.
- `match` must be exhaustive; arms are `pat => expr,` or `pat => { stmts; value }`.
- Comments are `/* */` only; indentation is tabs.

### 3. Compile, run and inspect

```bash
tallow check prog.tlw
tallow render prog.tlw -o prog.c             # or: tallowc prog.tlw -o prog.c
tallow build prog.tlw -o prog && ./prog      # render + gcc
gcc -std=gnu89 prog.c $(pkg-config --cflags --libs tallow-rt-1.0) -o prog   # by hand
tallow explain -l 12 prog.tlw                # the C for the item at line 12
tallow run script.tlw args...                # (0.8) cached build + run
tallow test src/                             # (0.8) test blocks
tallow check --caps prog.tlw                 # (0.18) capabilities the program needs (YAML)
tallow fuzz --seed 42 prog.tlw               # (0.31) contracts as tests: generate, check ensures, shrink
tallow build -g prog.tlw -o prog && gdb ./prog  # (0.19) step .tlw source; or `tallow dap`
tallow new app && cd app && tallow build     # (0.20) a tallow.yaml project
tallow run --watch app.tlw                   # (0.21) hot-reload on edit
tallow run --backend=suet --sandbox script.tlw  # (0.22) on the bytecode VM, sandboxed
tallow repl                                  # (0.22) read-eval-print loop
tallow repl --json                           # (0.33) the REPL for editors: JSON lines each way
```
Use `-I DIR` for module directories. Full options: [references/cli.md](references/cli.md).

### 4. Fix diagnostics

Diagnostics look like `file:line:col: error[E0501]: message` with a caret. Look the code up in [references/troubleshooting.md](references/troubleshooting.md) (common codes with fixes) or `docs/reference/diagnostics.org` (all codes). Fix the first error first; the parser suppresses cascades. `tallow explain E0613` (0.17) prints a code's explanation. Borrow-checker errors (E0613–E0620, 0.17) come with notes at the borrow and at the later use; see [references/ownership.md](references/ownership.md#borrow-checker-tallow-017).

### 5. Work on the tallow source tree

Read [references/building.md](references/building.md) and the repo's `AGENTS.md` first. Work in a worktree under `trees/`.
```bash
make -j8 && make tests                 # must pass, zero warnings
make DEBUG=1 SANITIZE=1 tests          # leaks / UB in tallow, runtime and generated code
make bootstrap-check                   # stage2 == stage3 C (from 0.2.0)
TLW_UPDATE_GOLDEN=1 make tests         # regenerate goldens, then review the diff
```
- Adding or changing a construct: follow [references/compiler-hacking.md](references/compiler-hacking.md) (lowering row + golden + run/errors case + docs + this skill, one commit).
- Bootstrap stages, `bootstrap/tallowc.c`, `make regen-bootstrap`, the fixpoint, two-step changes: [references/bootstrap.md](references/bootstrap.md).
- Tests (layers, corpus layout, goldens, robustness, fuzzing): [references/testing.md](references/testing.md).
- Releasing (version bump in the merge commit, annotated tag, push): [references/releasing.md](references/releasing.md).

### 6. Verify

Run the program or the relevant `make` targets and report what ran. For generated-code problems compile the C with `-Wall -Wextra -Werror` and run under `-fsanitize=address,undefined`; see [references/troubleshooting.md](references/troubleshooting.md).

## Output Format

- Tallow sources: `.tlw` files using tabs and `/* */` comments, with explicit `own`/`borrow` on pointer-crossing signatures.
- For compiler work: code + tests (`tests/corpus/...`, unit tests) + `docs/**/*.org` + `skills/tallow/references/*.md` in the same change, Conventional Commit messages.
- A short report: what was written or changed, the commands run and their results, any Fedora packages needed.

## Examples

### Example: write and run a small program

**Input:** "Write a tallow program that counts words from stdin."

**Result:** `wc.tlw`:
```tallow
fn main() -> int ! GError {
	let text = read_stdin()?;
	var counts: {str: i64} = {};
	for line in text.lines() {
		for w in line.split(" ") {
			if w.len() > 0 {
				counts[w] = (counts[w] ?? 0) + 1;
			}
		}
	}
	for w in counts.keys() {
		print("${counts[w] ?? 0:>6} ${w}");
	}
	return 0;
}
```
Then `tallow build wc.tlw -o wc && printf 'a b a\n' | ./wc` prints `     2 a` and `     1 b`.

### Example: explain a rejection

**Input:** `error[E0601]: field 'name' needs an owned 'str' but this value is borrowed`

**Result:** The parameter borrows the string and the struct field owns it; write `User { name = name.dup() }` or make the parameter `own str` so the caller moves it in.

### Example: add a construct to the compiler

**Input:** "Add a `str.count(sub)` method."

**Result:** add `extern fn str_count(s: str, sub: str) -> i64 = "tlw_str_count";` to `std/tallow/prelude.tlw`, implement and document `tlw_str_count` in `src/runtime/tlw-str.{h,c}` with a runtime unit test, add a `tests/corpus/run/` case, update `docs/reference/stdlib.org`, `docs/reference/runtime.org` and `references/language.md`, then `make tests`.

## Constraints

- Never claim a feature works on a version that does not have it; check with `tallow --version` and the roadmap.
- Do not silence warnings in generated or hand-written C; fix the lowering or the source.
- Do not edit goldens by hand; regenerate with `TLW_UPDATE_GOLDEN=1` and review.
- Do not install host packages, push, tag or bump versions unless the task is a release done per `AGENTS.md`.
- `src/compiler/` may only use constructs the checked-in `bootstrap/tallowc.c` compiles: land a construct, `make regen-bootstrap`, then use it. Never hand-edit `bootstrap/`.
