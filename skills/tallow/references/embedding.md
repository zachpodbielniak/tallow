# Embedding: libtallow-1.0

The compiler as a GObject library (0.12). `#include <tallow.h>`, `pkg-config --cflags --libs tallow-1.0 tallow-rt-1.0`; GIR namespace `Tallow-1.0` (`make GIR=1 gir`). Full API: `docs/reference/libtallow.org`; internals: `docs/compiler/embedding.org`.

| Call | Does |
|------|------|
| `tallow_compiler_new()` | defaults: std from the source tree or installed, `#line` on, backend auto, cache `$XDG_CACHE_HOME/tallow/jit` |
| `set_std_dir` / `add_include_dir` / `set_line_directives` / `set_backend` / `set_cache_dir` | options (also GObject properties `std-dir`, `line-directives`, `backend`, `cache-dir`) |
| `check_file(path)` / `check_source(path, text)` | load + check; `text` stands in for the file (unsaved buffer) |
| `render_file` / `render_source` | C text; `get_header()` after |
| `load_file` / `load_source` | render, compile to `CACHE/KEY/module.so` (SHA-256 of C + flags + backend), open → `TallowModule` |
| `get_report()` / `get_diagnostics()` | last compile: CLI-formatted text / `GPtrArray` of `TallowDiagnostic {file,line,col,code,message}` |
| `tallow_module_lookup(m, "fn")` | C address of a program function (top-level fns keep their names) |
| `tallow_module_run_main(m, args, &err)` | runs `main` in process (`args`: `GPtrArray` of utf8, nullable); returns its status |
| `tallow_module_get_from_cache` / `has_main` / `get_path` | |

Errors (`TALLOW_COMPILER_ERROR`): `FAILED` (diagnostics; message = report), `TOOLCHAIN` (C did not compile / gcc or pkg-config missing), `LOAD` (dlopen failed, no main), `IO` (cache).

Backends: `GCCJIT` = libgccjit as an in-process driver (empty context + `gcc_jit_context_add_driver_option(module.c)`, output DYNAMIC_LIBRARY; gcc's messages go to stderr); `GCC` = `gcc -shared -fPIC` subprocess (stderr in the error). `AUTO` picks GCCJIT when built with it (`GCCJIT=auto|1|0`, package `libgccjit-devel`).

Rules that bite:
- Modules link `-Bsymbolic` and open `BIND_LOCAL`: program symbols never bind to the host's (a Tallow host exports `tlw_user_main` too).
- A program's `exit`/panic/assert/crash ends the host — subprocess for untrusted code.
- Don't use `lookup()` addresses after the module's last unref.
- One `TallowCompiler` per thread at a time.

From Tallow (GIR): `import Tallow from gir "Tallow-1.0";` with `TALLOW_GIR_PATH` at the `.gir`; `let m = c.load_source("y.tlw", src)?; let st = m.run_main(["arg"])?;` — see `tests/libtallow/embed.tlw`. Link `-ltallow-1.0 -ltallow-rt-1.0`.
