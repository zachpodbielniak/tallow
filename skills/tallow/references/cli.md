# Command line

## tallow (self-hosted; `tallowc` = `tallow render`)

Exit 0 ok, 1 compile errors (stderr), 2 usage; `run`/`test` return the program's status. (`tallow0`, the stage-0 CLI, was retired in 0.11.0.)

| Command | Since |
|---------|-------|
| `tallow render FILE [-o out.c] [-H out.h] [--gir Ns-1.0.gir]` | 0.2 (`-H`/`--gir` 0.3) |
| `tallow check FILE` | 0.2 |
| `tallow build FILE [-o prog] [-v]` (links GIR pkg-config packages) | 0.2 |
| `tallow explain [-l LINE] [--c-only] FILE` (item source, then its C) | 0.3 |
| `tallow run [--rebuild] FILE [ARGS...]` (cache: `$XDG_CACHE_HOME/tallow/run/HASH`) | 0.8 |
| `tallow run --watch [-I DIR] [--std DIR] [-v] FILE [ARGS...]`: execs `tallow-watch` (beside `tallow`, else PATH): runs main in process via libtallow (reloadable), rebuilds on change of FILE or an import, swaps on the program's main loop; prints `tallow: reloaded FILE` or `tallow: FILE not reloaded:` + diagnostics/layout diff (old code keeps running); reruns main after it returns; Ctrl-C = 130 | 0.21 |
| `tallow test [PATHS] [-p PATH] [--tap]` (dirs searched; keep-going) | 0.8 |
| `tallow fmt [-w] [--check] FILES` (indentation/blank lines only; tokens never change) | 0.9 |
| `tallow verify [--no-overflow] [--timeout S] [--no-counterexample] [-o DIR] FILE` (prove contracts with z3/cvc5; exit 1 on a failed/unknown obligation) | 0.15 |
| `tallow lsp` (also `tallow-lsp`): diagnostics, hover (decl + C), definition, formatting | 0.9 |
| `tallow version`, `--version`, `--license`, `--help` | 0.2 |

Shared options: `-I DIR` (module search path, repeatable), `--std DIR`, `--no-line`, `--no-prelude`. `--test` renders/builds the test runner. `--reloadable` (render/build/explain, 0.21) emits the hot-reloadable form (function table + `tlw_reload_info()`). Env: `TALLOW_GIR_PATH` (extra `.gir` dirs), `XDG_CACHE_HOME` (run/test cache), `TALLOW_SMT` (verify's solver). `-DTLW_CONTRACTS=0` on the C drops contract checks.

## Building rendered C by hand

```bash
gcc -std=gnu89 prog.c $(pkg-config --cflags --libs tallow-rt-1.0) -o prog
# from a source tree (not installed):
gcc -std=gnu89 -Iruntime prog.c build/release/libtallow-rt-1.0.a $(pkg-config --cflags --libs gio-2.0) -lm -o prog
```
