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
| `tallow test [PATHS] [-p PATH] [--tap]` (dirs searched; keep-going) | 0.8 |
| `tallow fmt [-w] [--check] FILES` (indentation/blank lines only; tokens never change) | 0.9 |
| `tallow verify [--no-overflow] [--timeout S] [--no-counterexample] [-o DIR] FILE` (prove contracts with z3/cvc5; exit 1 on a failed/unknown obligation) | 0.15 |
| `tallow run --backend=suet [SANDBOX OPTS] FILE [ARGS...]` (bytecode VM, no gcc; see suet.md) | 0.22 |
| `tallow repl [SANDBOX OPTS]` (statements, expressions printed, items kept) | 0.22 |
| `tallow lsp` (also `tallow-lsp`): diagnostics, hover (decl + C), definition, formatting | 0.9 |
| `tallow version`, `--version`, `--license`, `--help` | 0.2 |

Shared options: `-I DIR` (module search path, repeatable), `--std DIR`, `--no-line`, `--no-prelude`. `--test` renders/builds the test runner. Env: `TALLOW_GIR_PATH` (extra `.gir` dirs), `XDG_CACHE_HOME` (run/test cache), `TALLOW_SMT` (verify's solver). `-DTLW_CONTRACTS=0` on the C drops contract checks.

## tallow-suet (0.22)

What `tallow run --backend=suet` and `tallow repl` hand over to (installed beside `tallow`). `tallow-suet run|repl|disasm [OPTS] [FILE [ARGS]]`. Sandbox options: `--max-steps N`, `--max-mem BYTES`, `--max-depth N` (default 100000), `--sandbox` (no capabilities, no foreign C), `--allow fs:DIR|fs-write:DIR|net|exec|env:NAME|env:*` (repeatable, implies `--sandbox`), `--gir Ns|Ns.*|Ns.fn` (repeatable allowlist), `--no-c`. Exit: the program's status; 1 for `tallow: suet: limit reached: ...` / `sandbox: denied ...`; 2 for `tallow: suet cannot run FILE yet:` (list follows). Panics abort exactly like native (134).

## Building rendered C by hand

```bash
gcc -std=gnu89 prog.c $(pkg-config --cflags --libs tallow-rt-1.0) -o prog
# from a source tree (not installed):
gcc -std=gnu89 -Iruntime prog.c build/release/libtallow-rt-1.0.a $(pkg-config --cflags --libs gio-2.0) -lm -o prog
```
