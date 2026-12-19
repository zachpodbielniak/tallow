# Command line

## tallow (self-hosted; `tallowc` = `tallow render`)

Exit 0 ok, 1 compile errors (stderr), 2 usage; `run`/`test` return the program's status. (`tallow0`, the stage-0 CLI, was retired in 0.11.0.)

| Command | Since |
|---------|-------|
| `tallow render FILE [-o out.c] [-H out.h] [--public-header api.h] [--gir Ns-1.0.gir]` | 0.2 (`-H`/`--gir` 0.3; `--public-header` 0.27: the root module's API alone, GTK-Doc from doc comments) |
| `tallow check FILE` | 0.2 |
| `tallow check --caps FILE` (YAML: `program`, `sandbox` (`true`/`false`/`deferred` 0.24), `granted`, `needs`, per-function `needs`/`granted`) | 0.18 |
| `tallow build FILE [-o prog] [-v]` (links GIR pkg-config packages) | 0.2 |
| `tallow explain [-l LINE] [--c-only] FILE` (item source, then its C) | 0.3 |
| `tallow explain E0613` (what a diagnostic means, how to fix it) | 0.17 |
| `tallow run [--rebuild] FILE [ARGS...]` (cache: `$XDG_CACHE_HOME/tallow/run/HASH`) | 0.8 |
| `tallow run --watch [-I DIR] [--std DIR] [-v] FILE [ARGS...]`: execs `tallow-watch` (beside `tallow`, else PATH): runs main in process via libtallow (reloadable), rebuilds on change of FILE or an import, swaps on the program's main loop; prints `tallow: reloaded FILE` or `tallow: FILE not reloaded:` + diagnostics/layout diff (old code keeps running); reruns main after it returns; Ctrl-C = 130. 0.29: `@state` kept; a layout change runs the `@migrate` fn (`tallow: migrated the state of FILE with NAME`), none → refused with the running decl | 0.21 |
| `tallow test [PATHS] [-p PATH] [--tap]` (dirs searched; keep-going) | 0.8 |
| `tallow fmt [-w] [--check] FILES` (indentation/blank lines only; tokens never change; `}, \(b) {` between lambda arguments sits with the call, 0.25.1; `inline` block bodies copied as written, comment lines laid out as the code after them, `| Variant {` fields indented under the `|`, 0.25.2) | 0.9 |
| `tallow verify [--no-overflow] [--timeout S] [--no-counterexample] [-o DIR] FILE` (prove contracts with z3/cvc5; exit 1 on a failed/unknown obligation) | 0.15 |
| `tallow fuzz [-f FN...] [--runs N] [--seed S] [--max-len N] [--timeout SECS] [--unproven] [--tap] [-o HARNESS.tlw] FILE` (or no FILE in a project: every source with a contract): inputs from each contracted function's param types + `requires` (comparisons with constants become bounds: literals and named constants incl. unfolded `let LIM = 100;`, `-LIM`, `M.LIM`, 0.35.2; also 0.35.2: `X + k` sides, bounds between params (`i < xs.len()`, `lo <= hi`) drawn dependently in dependency order, and `||` of constant ranges on one number param as alternatives (`c in [48, 57] | [97, 102]`); 0.35.3: integer-array element facts are read too: `forall x in xs: lo <= x && x <= hi` / `forall i in 0..xs.len(): ..xs[i]..` / `forall i, x in xs` bound every element (constant, or another param drawn first: `forall x in ls: x <= b.len()`), `forall i in 1..xs.len(): xs[i - 1] < xs[i]` (or `<=`; or `0..xs.len() - 1` with `xs[i]`/`xs[i + 1]`) draws sorted (deduped when strict), `xs[K] == c` pins an element (min len K+1; sorted: K = 0 only), `xs[0] >= c` / `xs[xs.len() - 1] <= n` on a sorted array bound every element; report `xs[..] in [0, 9]`, `ls[..] <= b.len()`, `xs ascending (<)`, `xs[0] == 0`; plans without them draw as before (seeds reproduce); the rest filter in the harness, rejection % reported); run-time contract checks are the oracle; a crash/abort/timeout/exit in the child harness is that input's failure; shrunk to a minimal call, printed with seed + `reproduce:` command; exit 1 on a failure; E1201 unknown `-f`, E1202 nothing to fuzz; methods and async fns are skipped; generic fns (0.35.2) are fuzzed through the first instantiation that checks (each type var i64, then str; a constrained one the module's structs/sums implementing its ifaces; report names it `T = i64`, skip lists each failed instantiation's error; dict generics skipped on suet); 0.35.2: unit-carrying params (`i64<ms>`, scaled, other modules' units, unit-generic fns called with u = 1) build, with the unit re-added in the harness and in counterexamples (`f(3<ms>)`); 0.34: sizes grow QuickCheck-style over `--runs` (small first, domain bounds always mixed in), integer sides `requires` leaves open capped at `--max-int N` (default 1000000; `--full-range` = whole type) so unbounded counts don't hang, strings are UTF-8 (multi-byte, CJK, combining, control, no NUL; `--ascii` for ASCII; shrink by whole chars toward ASCII), `--backend=suet` runs the harness on the VM (runtime `tlw_fuzz_alarm` timeout, child-process isolation, `N/M lines covered` per passing function); requires with quantifiers are copied into the harness filter; C deps via `--c-include DIR`/`--pkg NAME`/`--cflags`/`--libs` (0.32.3, repeated in `reproduce:`); project mode skips sources without a contract word (or the `-f` names) before loading them | 0.31 |
| `tallow build [-t NAME]` / `tallow run [-t NAME] [-- ARGS]` / `tallow check` with no FILE: the project of the nearest `tallow.yaml` (outputs in `build/`) | 0.20 |
| `tallow test [PATHS]` in a project: manifest `sources` on the search path; no PATHS = manifest `tests` | 0.20 |
| `tallow new NAME [--lib]` (tallow.yaml, src/, tests/, .gitignore, three-file Makefile calling tallow) | 0.20 |
| `tallow list-packages [-t NAME]` (Fedora packages, sorted, one per line) / `tallow manifest [FILE]` (resolved manifest) | 0.20 |
| `tallow run --backend=suet [SANDBOX OPTS] FILE [ARGS...]` (bytecode VM, no gcc; see suet.md) | 0.22 |
| `tallow run --backend=suet --record TRACE FILE [ARGS]`, `--replay TRACE [FILE]` (record a run, replay it exactly; suet.md) | 0.32 |
| `tallow repl [SANDBOX OPTS]` (statements, expressions printed, items kept) | 0.22 |
| `tallow repl --json` (editors: one JSON object per line each way; `eval`/`complete`/`type`/`items`/`reset` with an echoed `id`; `value`/`output`/`error` {code, span}/`incomplete`/`candidates`/`exit`; `{"kind":"ready","version"}` first; docs/compiler/suet.org#repl-json) | 0.33 |
| `tallow lsp` (also `tallow-lsp`): the language server; see "Language server" below | 0.9, complete 0.26 |
| `tallow dap` (also `tallow-dap`): Debug Adapter Protocol over gdb; see [debugging.md](debugging.md) | 0.19 |
| `tallow version`, `--version`, `--license`, `--help` | 0.2 |

Shared options: `-I DIR` (module search path, repeatable), `--std DIR`, `-g`/`--debug` (render/build: `#line` per C line; build at `-O0 -g3`; 0.19), `--no-line`, `--no-prelude`. `--test` renders/builds the test runner. C deps for a file (0.32.3, build/run/test/fuzz, before FILE; added after a project's tallow.yaml): `--c-include DIR` (= yaml `include`, gcc `-I`; `-I` itself is the module path), `--pkg NAME` (= `uses`), `--cflags FLAGS`, `--libs FLAGS`. `--reloadable` (render/build/explain, 0.21) emits the hot-reloadable form (function table + `tlw_reload_info()`). `--export-imports` (render/build/explain, 0.41.0) keeps the C of imported modules external, for C that calls their functions; by default it is `static`, so two renders that import one module link into one program (lowering.md). Env: `TALLOW_GIR_PATH` (extra `.gir` dirs), `XDG_CACHE_HOME` (run/test cache), `TALLOW_SMT` (verify's solver). `-DTLW_CONTRACTS=0` on the C drops contract checks. `TLW_CAPS_DEBUG=1` makes a sandboxed program print its Landlock rules (0.18).

## Projects: tallow.yaml (0.20)

```yaml
name: weather                   # required: [A-Za-z_][A-Za-z0-9_-]*
version: 1.2.0                  # default 0.1.0
license: AGPL-3.0-or-later      # the default
description: "Forecasts"
sources: [src]                  # default [src]: -I for every command
include: [include]              # C include dirs for gcc
uses: [libsoup-3.0, sqlite3]    # pkg-config names, linked by every target
cflags: -DDEBUG=1
libs: -lm
tests: [tests]                  # default: sources + tests
targets:                        # default: one program named `name`, entry src/main.tlw
  weather: {}                   # kind program, entry src/main.tlw -> build/weather
  libweather:                   # -> build/libweather.so, .h, Weather-1.0.gir/.typelib
    kind: library
    entry: src/weather.tlw      # library default: src/NAME.tlw
    header: true                # default true
    gir: Weather-1.0
```

- Found in cwd or a parent; with a FILE argument every command behaves as without a manifest. No manifest and no FILE: E0905 (exit 2).
- YAML subset (reader in `tallowc.yaml`): block maps/lists, `- key: v` items, flow lists of scalars, `{}`, plain/'single'/"double" one-line scalars, `#` comments, leading `---`, `...`. Anchors, tags, `|`/`>`, flow maps, nested flow, `? ` keys, second document: E0902. Malformed (dup key, tabs, bad indentation, unterminated quote): E0901. Unknown key: E0903. Wrong value: E0904.
- `uses` packages are checked with `pkg-config --exists` (a missing one prints its Fedora package); `list-packages` maps pkg-config names to Fedora `-devel` packages (unknown: `pkgconfig(NAME)`).
- Reference: `docs/reference/manifest.org`; example: `examples/tally/`.

## tallow-suet (0.22)

What `tallow run --backend=suet` and `tallow repl` hand over to (installed beside `tallow`). `tallow-suet run|repl|disasm [OPTS] [FILE [ARGS]]`. Sandbox options: `--max-steps N`, `--max-mem BYTES`, `--max-depth N` (default 100000), `--sandbox` (no capabilities, no foreign C), `--allow CAP` with `uses`' runtime strings: `fs[:DIR]` (rw), `fs.read[:DIR]`, `fs.write[:DIR]`, `net[:PORT]`, `net.connect[:PORT]`, `net.bind[:PORT]`, `exec[:PATH]`, `env`/`env:NAME`, `ffi`, `gui` (repeatable, implies `--sandbox`; intersected with the program's own `uses`, never widens it), `--gir Ns|Ns.*|Ns.fn` (repeatable allowlist; none given = every namespace), `--no-gir` (0.25.1: only what `--gir` lists, so none without one), `--no-c`, `--json` (0.33, `repl` only), `--record TRACE` / `--replay TRACE` (0.32; replay: recorded args, FILE optional, divergence `tallow: suet: replay diverged at event N (step S): ...` status 1, another program's trace or no trace status 2). `tallow-suet dap` (0.32): the suet debugger `tallow dap` hands `"backend": "suet"` launches to. Exit: the program's status; 1 for `tallow: suet: limit reached: ...` / `sandbox: denied ...`; 2 for `tallow: suet cannot run FILE yet:` (list follows). Panics abort exactly like native (134).

## Building rendered C by hand

```bash
gcc -std=gnu89 prog.c $(pkg-config --cflags --libs tallow-rt-1.0) -o prog
# from a source tree (not installed):
gcc -std=gnu89 -Iruntime prog.c build/release/libtallow-rt-1.0.a $(pkg-config --cflags --libs gio-2.0) -lm -o prog
```

## Language server (0.26)

`tallow lsp` speaks LSP on stdio. It answers: diagnostics (pushed after 250 ms of quiet, checked in a forked child so requests never wait; also pulled with `textDocument/diagnostic`; borrow-checker notes as `relatedInformation`, unused bindings as hints), completion (`x.` fields/methods/GIR properties and signals/builtins, `Mod.` items, `Type.` variants and constructors, locals in scope, keywords, snippets; on `import` lines the module path segments of the search path (include dirs, tallow.yaml sources, the document's directory, std) and GIR namespaces (`Gtk from gir`), `gir` after `from`; on `uses` lines the capability names; these are read from the text, so the line need not parse; `completionItem/resolve` adds doc comments), signature help, hover (`(let) name: own T`, fields, items with their C), definition / declaration / typeDefinition / implementation, references, documentHighlight, prepareRename / rename, documentSymbol, workspace/symbol, semantic tokens (full, delta, range), inlay hints (types, parameter names), code actions (quick fixes for E0601 E0605 E0416 E0407 E0613-E0617 E0620 E1002 E1003 E0608 E0612 and missing imports; `source.organizeImports`), code lenses + `workspace/executeCommand` (`tallow.run`, `tallow.runTest`), formatting (document, range, on `}`), folding and selection ranges, call and type hierarchies, document links, incremental sync, `didChangeWatchedFiles`, `didChangeConfiguration`, `$/cancelRequest`, `$/progress`. `shutdown` waits at most 10 s (`TALLOW_LSP_FLUSH_MS`) for running checks, then kills them.

Completion and the other cursor requests work on code that does not parse: the server uses the current text, then the text with the cursor's line blanked, then the last text that parsed.

Settings (`initializationOptions`, or the `tallow` section of the workspace configuration): `includeDirs` (module directories), `std`, `inlayHints.types`, `inlayHints.parameterNames`. The nearest `tallow.yaml`'s `sources` are on the search path too. Positions are UTF-8 when the client offers it, else UTF-16.

```elisp
;; eglot (Doom: inside (after! eglot ...))
(add-to-list 'eglot-server-programs
             '(tallow-mode . ("tallow" "lsp" :initializationOptions (:includeDirs ["src"]))))
;; or per project, .dir-locals.el:
((nil . ((eglot-workspace-configuration . (:tallow (:includeDirs ["src"]))))))
```

Env: `TALLOW_LSP_DEBOUNCE_MS` (quiet time before a check, 250), `TALLOW_LSP_PROGRESS_MS` (when a running check reports progress, 400). Details and limits: `docs/compiler/lsp.org`.
