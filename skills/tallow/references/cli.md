# Command line

## tallow (self-hosted; `tallowc` = `tallow render`)

Exit 0 ok, 1 compile errors (stderr), 2 usage; `run`/`test` return the program's status. (`tallow0`, the stage-0 CLI, was retired in 0.11.0.)

| Command | Since |
|---------|-------|
| `tallow render FILE [-o out.c] [-H out.h] [--gir Ns-1.0.gir]` | 0.2 (`-H`/`--gir` 0.3) |
| `tallow check FILE` | 0.2 |
| `tallow check --caps FILE` (YAML: `program`, `sandbox` (`true`/`false`/`deferred` 0.24), `granted`, `needs`, per-function `needs`/`granted`) | 0.18 |
| `tallow build FILE [-o prog] [-v]` (links GIR pkg-config packages) | 0.2 |
| `tallow explain [-l LINE] [--c-only] FILE` (item source, then its C) | 0.3 |
| `tallow explain E0613` (what a diagnostic means, how to fix it) | 0.17 |
| `tallow run [--rebuild] FILE [ARGS...]` (cache: `$XDG_CACHE_HOME/tallow/run/HASH`) | 0.8 |
| `tallow run --watch [-I DIR] [--std DIR] [-v] FILE [ARGS...]`: execs `tallow-watch` (beside `tallow`, else PATH): runs main in process via libtallow (reloadable), rebuilds on change of FILE or an import, swaps on the program's main loop; prints `tallow: reloaded FILE` or `tallow: FILE not reloaded:` + diagnostics/layout diff (old code keeps running); reruns main after it returns; Ctrl-C = 130 | 0.21 |
| `tallow test [PATHS] [-p PATH] [--tap]` (dirs searched; keep-going) | 0.8 |
| `tallow fmt [-w] [--check] FILES` (indentation/blank lines only; tokens never change; `}, \(b) {` between lambda arguments sits with the call, 0.25.1; `inline` block bodies copied as written, comment lines laid out as the code after them, `| Variant {` fields indented under the `|`, 0.25.2) | 0.9 |
| `tallow verify [--no-overflow] [--timeout S] [--no-counterexample] [-o DIR] FILE` (prove contracts with z3/cvc5; exit 1 on a failed/unknown obligation) | 0.15 |
| `tallow build [-t NAME]` / `tallow run [-t NAME] [-- ARGS]` / `tallow check` with no FILE: the project of the nearest `tallow.yaml` (outputs in `build/`) | 0.20 |
| `tallow test [PATHS]` in a project: manifest `sources` on the search path; no PATHS = manifest `tests` | 0.20 |
| `tallow new NAME [--lib]` (tallow.yaml, src/, tests/, .gitignore, three-file Makefile calling tallow) | 0.20 |
| `tallow list-packages [-t NAME]` (Fedora packages, sorted, one per line) / `tallow manifest [FILE]` (resolved manifest) | 0.20 |
| `tallow run --backend=suet [SANDBOX OPTS] FILE [ARGS...]` (bytecode VM, no gcc; see suet.md) | 0.22 |
| `tallow repl [SANDBOX OPTS]` (statements, expressions printed, items kept) | 0.22 |
| `tallow lsp` (also `tallow-lsp`): diagnostics, hover (decl + C), definition, formatting | 0.9 |
| `tallow dap` (also `tallow-dap`): Debug Adapter Protocol over gdb; see [debugging.md](debugging.md) | 0.19 |
| `tallow version`, `--version`, `--license`, `--help` | 0.2 |

Shared options: `-I DIR` (module search path, repeatable), `--std DIR`, `-g`/`--debug` (render/build: `#line` per C line; build at `-O0 -g3`; 0.19), `--no-line`, `--no-prelude`. `--test` renders/builds the test runner. `--reloadable` (render/build/explain, 0.21) emits the hot-reloadable form (function table + `tlw_reload_info()`). Env: `TALLOW_GIR_PATH` (extra `.gir` dirs), `XDG_CACHE_HOME` (run/test cache), `TALLOW_SMT` (verify's solver). `-DTLW_CONTRACTS=0` on the C drops contract checks. `TLW_CAPS_DEBUG=1` makes a sandboxed program print its Landlock rules (0.18).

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

What `tallow run --backend=suet` and `tallow repl` hand over to (installed beside `tallow`). `tallow-suet run|repl|disasm [OPTS] [FILE [ARGS]]`. Sandbox options: `--max-steps N`, `--max-mem BYTES`, `--max-depth N` (default 100000), `--sandbox` (no capabilities, no foreign C), `--allow CAP` with `uses`' runtime strings: `fs[:DIR]` (rw), `fs.read[:DIR]`, `fs.write[:DIR]`, `net[:PORT]`, `net.connect[:PORT]`, `net.bind[:PORT]`, `exec[:PATH]`, `env`/`env:NAME`, `ffi`, `gui` (repeatable, implies `--sandbox`; intersected with the program's own `uses`, never widens it), `--gir Ns|Ns.*|Ns.fn` (repeatable allowlist; none given = every namespace), `--no-gir` (0.25.1: only what `--gir` lists, so none without one), `--no-c`. Exit: the program's status; 1 for `tallow: suet: limit reached: ...` / `sandbox: denied ...`; 2 for `tallow: suet cannot run FILE yet:` (list follows). Panics abort exactly like native (134).

## Building rendered C by hand

```bash
gcc -std=gnu89 prog.c $(pkg-config --cflags --libs tallow-rt-1.0) -o prog
# from a source tree (not installed):
gcc -std=gnu89 -Iruntime prog.c build/release/libtallow-rt-1.0.a $(pkg-config --cflags --libs gio-2.0) -lm -o prog
```
