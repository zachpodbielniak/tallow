# Command line

## tallow0 (stage 0)

```
tallow0 [-o OUT.c] [-I DIR]... [--std DIR] [--check] [--no-line] [--no-prelude] FILE.tlw
tallow0 --version | --license | --help
```
Exit 0 ok, 1 compile errors (stderr), 2 usage.

## tallow (self-hosted; `tallowc` = `tallow render`)

| Command | Since |
|---------|-------|
| `tallow render FILE [-o out.c] [-H out.h] [--gir Ns-1.0.gir]` | 0.2 (`-H`/`--gir` 0.3) |
| `tallow check FILE` | 0.2 |
| `tallow build FILE [-o prog] [-v]` (links GIR pkg-config packages) | 0.2 |
| `tallow explain [-l LINE] [--c-only] FILE` (item source, then its C) | 0.3 |
| `tallow run [--rebuild] FILE [ARGS...]` (cache: `$XDG_CACHE_HOME/tallow/run/HASH`) | 0.8 |
| `tallow test [PATHS] [-p PATH] [--tap]` (dirs searched; keep-going) | 0.8 |
| `tallow fmt [-w] [--check] FILES` (indentation/blank lines only; tokens never change) | 0.9 |
| `tallow lsp` (also `tallow-lsp`): diagnostics, hover (decl + C), definition, formatting | 0.9 |
| `tallow version`, `--version`, `--license`, `--help` | 0.2 |

Shared options: `-I DIR` (module search path, repeatable), `--std DIR`, `--no-line`, `--no-prelude`. `--test` renders/builds the test runner. Env: `TALLOW_GIR_PATH` (extra `.gir` dirs), `XDG_CACHE_HOME` (run/test cache).

## Building rendered C by hand

```bash
gcc -std=gnu89 prog.c $(pkg-config --cflags --libs tallow-rt-1.0) -o prog
# from a source tree (not installed):
gcc -std=gnu89 -Iruntime prog.c build/release/libtallow-rt-1.0.a $(pkg-config --cflags --libs gio-2.0) -lm -o prog
```
