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
| `set_reloadable(c, TRUE)` (0.21) | loads (and renders) use the reloadable form → modules accept `tallow_module_reload` |
| `tallow_module_reload(m, text_or_NULL, &err)` (0.21) | rebuild; on success the swap is queued on the load's main context; signal `reloaded(guint generation)`; refused → `FALSE` + `reload-failed(GError)`, old code keeps running |
| `tallow_module_watch(m, &err)` / `unwatch` (0.21) | GFileMonitor on `get_sources()` (root + imports), 150 ms debounce → `reload(NULL)`; file loads only |
| `get_generation` / `get_reloadable` / `get_sources` (0.21) | properties `generation`, `reloadable` |

Errors (`TALLOW_COMPILER_ERROR`): `FAILED` (diagnostics; message = report), `TOOLCHAIN` (C did not compile / gcc or pkg-config missing), `LOAD` (dlopen failed, no main), `IO` (cache), `RELOAD` (0.21: not reloadable, or a registered GType's layout changed; the message names each type with running/new layout).

Backends: `GCCJIT` = libgccjit as an in-process driver (empty context + `gcc_jit_context_add_driver_option(module.c)`, output DYNAMIC_LIBRARY; gcc's messages go to stderr); `GCC` = `gcc -shared -fPIC` subprocess (stderr in the error). `AUTO` picks GCCJIT when built with it (`GCCJIT=auto|1|0`, package `libgccjit-devel`).

Hot reload (0.21, `docs/compiler/embedding.org#reload`): `--reloadable` C makes each function a thunk `f` → `tlw_reload_fns.f` → `static f__rl`; GTypes are adopted from an earlier build when the layout fingerprint (kind, parent, fields + C types + own/prop, signals, interfaces, plain structs/sums held) matches. The swap (idle on the context that was thread-default at load) repoints every slot of every generation whose name + C signature match; lookup() pointers, vfuncs, signal handlers, GIR callbacks reach new code; lambdas made by old code keep old bodies; old .so's stay loaded until the module is finalized. A program must iterate its main context for the swap to happen. A registered GType's layout cannot change in-process (refused).

Rules that bite:
- Modules link `-Bsymbolic` and open `BIND_LOCAL`: program symbols never bind to the host's (a Tallow host exports `tlw_user_main` too).
- A program's `exit`/panic/assert/crash ends the host — subprocess for untrusted code.
- Don't use `lookup()` addresses after the module's last unref.
- One `TallowCompiler` per thread at a time.

From Tallow (GIR): `import Tallow from gir "Tallow-1.0";` with `TALLOW_GIR_PATH` at the `.gir`; `let m = c.load_source("y.tlw", src)?; let st = m.run_main(["arg"])?;` — see `tests/libtallow/embed.tlw`. Link `-ltallow-1.0 -ltallow-rt-1.0`.

## libtallow-suet-1.0 (0.22): the VM in process, sandboxed

`#include <tallow-suet.h>`, `pkg-config tallow-suet-1.0`, GIR `TallowSuet-1.0`. No C compiler; nothing the program does aborts the host. Full API: `docs/reference/libtallow-suet.org`.

| Call | Does |
|------|------|
| `tallow_suet_new()` | no limits, all capabilities (like native) |
| props `std-dir`, `max-steps`, `max-memory`, `max-depth` (100000), `sandbox` | limits; sandbox = only what is allowed |
| `allow_capability(s, "fs:DIR"/"fs.read:DIR"/"fs.write:DIR"/"net[.connect|.bind][:PORT]"/"exec[:PATH]"/"env[:NAME]"/"ffi"/"gui")` (intersected with the program's `uses`; host never kernel-confined), `allow_gir(s, "Ns"/"Ns.*"/"Ns.fn")`, `add_include_dir` | policy (capability turns sandbox on) |
| `run_file(s, path, argv, &status, &err)` / `run_source(s, name, text, argv, &status, &err)` | whole program; TRUE + exit status when it ran to an end |
| `eval(s, input, &err)` / `reset(s)` | REPL session (items + bindings kept); a failed input changes nothing |
| `disassemble(s, path, source, &err)` | bytecode listing |

Errors (`TALLOW_SUET_ERROR`): `COMPILE` (report), `UNSUPPORTED` (list), `PANIC` (incl. contracts), `LIMIT`, `DENIED`, `FAILED` (main's error; any failed `eval`), `CALL` (symbol/typelib missing). A denied *fallible* call is an error value the program handles, not a host error. Output goes to the process stdout.

