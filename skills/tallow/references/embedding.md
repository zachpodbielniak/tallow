# Embedding: libtallow-1.0

The compiler as a GObject library (0.12). `#include <tallow.h>`, `pkg-config --cflags --libs tallow-1.0 tallow-rt-1.0`; GIR namespace `Tallow-1.0` (`make GIR=1 gir`). Full API: `docs/reference/libtallow.org`; internals: `docs/compiler/embedding.org`. Since 0.27 the library is Tallow: `src/compiler/libtallow/lib.tlw` (classes, load, reload, watch), `compile.tlw` (one compile), `load.tlw` (flags, cache key, swap plan), `native.tlw` (the only C: build constants, libgccjit, GModule symbols, calling `main`, the reload table); `tallow.h` includes the generated, tracked `src/libtallow/tallow-api.h` (`--public-header`, refreshed by the build); exports are listed in `src/libtallow/libtallow.map`. `tallow-watch` is `src/watch/tallow-watch.tlw`, importing the `Tallow-1.0.gir` tallow writes for lib.tlw (`build/*/libtallow/`).

| Call | Does |
|------|------|
| `tallow_compiler_new()` | defaults: std from the source tree or installed, `#line` on, backend auto, cache `$XDG_CACHE_HOME/tallow/jit` |
| `set_std_dir` / `add_include_dir` / `set_line_directives` / `set_backend` / `set_cache_dir` | options (also GObject properties `std-dir`, `line-directives`, `backend`, `cache-dir`) |
| `check_file(path)` / `check_source(path, text)` | load + check; `text` stands in for the file (unsaved buffer) |
| `render_file` / `render_source` | C text; `get_header()` after |
| `load_file` / `load_source` | render, compile to `CACHE/KEY/module.so` (SHA-256 of C + flags + backend), open → `TallowModule` |
| `get_report()` / `get_diagnostics()` | last compile: CLI-formatted text / `GPtrArray` of `TallowDiagnostic {file,line,col,code,message}` |
| `tallow_module_lookup(m, "fn")` | C address of a root-module function (top-level fns keep their names); imported modules' functions are `static` since 0.41.0, found only in a reloadable build |
| `tallow_module_run_main(m, args, &err)` | runs `main` in process (`args`: `GPtrArray` of utf8, nullable); returns its status |
| `tallow_module_get_from_cache` / `has_main` / `get_path` | |
| `set_reloadable(c, TRUE)` (0.21) | loads (and renders) use the reloadable form → modules accept `tallow_module_reload` |
| `tallow_module_reload(m, text_or_NULL, &err)` (0.21) | rebuild; on success the swap is queued on the load's main context; signal `reloaded(guint generation)`; refused → `FALSE` + `reload-failed(GError)`, old code keeps running |
| `tallow_module_watch(m, &err)` / `unwatch` (0.21) | GFileMonitor on `get_sources()` (root + imports), 150 ms debounce → `reload(NULL)`; file loads only |
| `get_generation` / `get_reloadable` / `get_sources` (0.21) | properties `generation`, `reloadable` |
| signal `state-migrated(guint generation, const gchar *migration)` (0.29) | the `@state` layout changed and the named `@migrate` fn carried it (emitted at the swap before `reloaded`); the module owns the state cell (exported `tlw_state_cell` of every build points at it), freed at finalize |

Errors (`TALLOW_COMPILER_ERROR`): `FAILED` (diagnostics; message = report), `TOOLCHAIN` (C did not compile / gcc or pkg-config missing), `LOAD` (dlopen failed, no main), `IO` (cache), `RELOAD` (0.21: not reloadable, or a registered GType's layout changed; the message names each type with running/new layout).

Backends: `GCCJIT` = libgccjit as an in-process driver (empty context + `gcc_jit_context_add_driver_option(module.c)`, output DYNAMIC_LIBRARY; gcc's messages go to stderr); `GCC` = `gcc -shared -fPIC` subprocess (stderr in the error). `AUTO` picks GCCJIT when built with it (`GCCJIT=auto|1|0`, package `libgccjit-devel`).

Hot reload (0.21, `docs/compiler/embedding.org#reload`): `--reloadable` C makes each function a thunk `f` → `tlw_reload_fns.f` → `static f__rl`; GTypes are adopted from an earlier build when the layout fingerprint (kind, parent, fields + C types + own/prop, signals, interfaces, plain structs/sums held) matches. The swap (idle on the context that was thread-default at load) repoints every slot of every generation whose name + C signature match; lookup() pointers, vfuncs, signal handlers, GIR callbacks reach new code; lambdas made by old code keep old bodies; old .so's stay loaded until the module is finalized. A program must iterate its main context for the swap to happen. A registered GType's layout cannot change in-process (refused). 0.29: the `@state` struct is planned by pure `libtallow.load.plan_state` (Keep / Migrate / Refuse); a migration runs first in a `fork`ed child (`state_migrate_trial`, 30 s), then in process; `TlwReloadInfo` ABI 2 ends with `TlwReloadState *`.

Rules that bite:
- Modules link `-Bsymbolic` and open `BIND_LOCAL`: program symbols never bind to the host's (a Tallow host exports `tlw_user_main` too).
- A program's `exit`/panic/assert/crash ends the host — subprocess for untrusted code.
- Don't use `lookup()` addresses after the module's last unref.
- One `TallowCompiler` per thread at a time.

From Tallow (GIR): `import Tallow from gir "Tallow-1.0";` with `TALLOW_GIR_PATH` at the `.gir`; `let m = c.load_source("y.tlw", src)?; let st = m.run_main(["arg"])?;` — see `tests/libtallow/embed.tlw`. Link `-ltallow-1.0 -ltallow-rt-1.0`.

## libtallow-suet-1.0 (0.22): the VM in process, sandboxed

`#include <tallow-suet.h>`, `pkg-config tallow-suet-1.0`, GIR `TallowSuet-1.0`. Since 0.28 written in Tallow: `src/compiler/suet/api.tlw` (`@gtype(final, opaque) Suet`, `@gtype(boxed, refcounted, opaque) SuetValue`, `@gerror SuetError`), `--public-header` → tracked `src/libtallow-suet/tallow-suet-api.h`; `tallow-suet-abi.h` (hand-written) declares `TallowSuetHostFunc` and run_file/run_source/add_host_function/list_functions/get_function_signature/call, defined in api.tlw's top-level `inline c`. No C compiler; nothing the program does aborts the host. Full API: `docs/reference/libtallow-suet.org`. Uninstalled tree (0.25.1): `PKG_CONFIG_PATH=TREE/build/release` picks `NAME-uninstalled.pc` (src/ headers, build libs, rpath); libtallow/libtallow-suet find libtallow-rt via `$ORIGIN`. One runtime per process: `tallow-suet-1.0.pc`/`tallow-1.0.pc` `Requires: tallow-rt-1.0` (shared); never link `libtallow-rt-1.0.a` too (a second copy warns `libtallow-rt is loaded twice`); `tallow build` of a program importing `TallowSuet-1.0`/`Tallow-1.0` GIR (they carry `<package>` since 0.25.1) links the shared runtime. Fully static host (0.35.4): `libtallow-suet-1.0.a` (built by `make suet`, installed) + `-Wl,--whole-archive libtallow-rt-1.0.a -Wl,--no-whole-archive` + `-rdynamic` + libffi + girepository-2.0, no shared runtime (still one copy; the VM dlsyms the runtime from the executable). Contract violations in compiled Tallow called for untrusted input (0.35.4): `tlw_contract_set_handler(fn, data)` (per thread, cleared while it runs, must `siglongjmp` out; `tlw_contract_get_handler` to restore) turns an abort into a host error; safe for `requires` (checked before the body), may leak on `ensures` (`docs/reference/runtime.org#contract-handler`).

| Call | Does |
|------|------|
| `tallow_suet_new()` | no limits, all capabilities (like native) |
| props `std-dir`, `max-steps`, `max-memory`, `max-depth` (100000), `sandbox` | limits; sandbox = only what is allowed |
| `allow_capability(s, "fs:DIR"/"fs.read:DIR"/"fs.write:DIR"/"net[.connect|.bind][:PORT]"/"exec[:PATH]"/"env[:NAME]"/"ffi"/"gui"/"stdin")` (`"stdin"`: 0.42, host only; intersected with the program's `uses`; host never kernel-confined), `allow_gir(s, "Ns"/"Ns.*"/"Ns.fn")` (empty list = every namespace unless `restrict-gir`/`set_restrict_gir(s, TRUE)`, 0.25.1: then none), `add_include_dir` | policy (capability turns sandbox on) |
| `run_file(s, path, argv, &status, &err)` / `run_source(s, name, text, argv, &status, &err)` | whole program; TRUE + exit status when it ran to an end |
| `eval(s, input, &err)` / `reset(s)` | REPL session (items + bindings kept); a failed input changes nothing |
| `disassemble(s, path, source, &err)` | bytecode listing |

Errors (`TALLOW_SUET_ERROR`): `COMPILE` (report), `UNSUPPORTED` (list), `PANIC` (incl. contracts), `LIMIT`, `DENIED`, `FAILED` (main's error; any failed `eval`), `CALL` (symbol/typelib missing), and (0.23) `NOT_LOADED`, `NOT_FOUND`, `ARGS` (marshalling), `BUSY` (re-entry). A denied *fallible* call is an error value the program handles, not a host error. Output goes to the process stdout unless an `output` handler is connected.

### Plugin host (0.23)

| Call | Does |
|------|------|
| `add_module_source(s, "szzl", src)` | `import szzl;` works (override at `<host>/szzl.tlw`); its externs need no `ffi` |
| `add_host_function(s, "szzl_now", func, data, destroy)` | `extern fn ... = "szzl_now"` calls `gboolean func(TallowSuet*, const GValue *args, guint n, GValue *result, gpointer data, GError **err)`; bound = granted (sandbox lets it through) |
| `load_file(s, path, &err)` / `load_source(s, name, text, &err)` | check + compile, keep program + heap; runs nothing (no `main` needed; no module initialisers exist) |
| `has_function` / `list_functions` / `is_loaded` / `unload` | root-module non-generic fns are callable |
| `get_function_signature(s, name, &param_names, &param_types, &result_type, &fallible, &error)` | 0.25.1: strv names, strv Tallow type names (`get_type_name` spelling), result type (`"()"`; success type if `! GError`), fallible; all outs optional; `NOT_LOADED` / `NOT_FOUND` |
| `call(s, "on_event", args, n, &result, &err)` | per-call limits (steps restart), sandbox; failure leaves heap + values intact |
| `TallowSuetValue` (boxed): `ref/unref`, `get_suet`, `get_type_name`, `to_variant` | a GC root while referenced; belongs to its `TallowSuet` and load generation |
| `begin_call(s, name, args, n, &err)` -> `TallowSuetTask` (0.38, refcounted boxed) | a call that runs in slices; nothing runs until resumed; one live task per `TallowSuet` (`call`/`begin_call`/`load_*`/`value_new_from_variant` -> `BUSY` meanwhile; values, `run_*`, `eval` fine) |
| `task_resume(t, max_steps, &err)` -> `TallowSuetTaskStatus` | `RUNNING` (slice budget spent, call kept), `YIELDED` (a host fn called `host_yield`), `DONE` (`task_get_result(t, &gvalue, &err)`, readable again), `FAILED` (err set: anything `call` fails with, `ARGS` for a bad resume value, `CANCELLED`; task over). `max_steps` 0 = no slice budget. `max-steps` property = one hard limit over all slices and yields (counts from `begin_call`, `task_get_steps`); limits/sandbox fixed at `begin_call`. An ended task answers its status (and a copy of its error) again |
| `host_yield(s)` (inside a host fn) / `task_set_resume_value(t, gvalue)` | suspend right after the host fn returns (its result or error is dropped, request left pending); next resume makes the resume value that call's result, unstaged by the extern's result type (`NULL`/unset = `()`/`none`; misfit -> task `FAILED`/`ARGS`). `host_yield` is `FALSE` outside a task slice (`call`, `run_*`, `eval`): answer directly. No resume-with-error |
| `task_cancel(t)`, last `task_unref`, `unload` | end the call anywhere (frames dropped by `vm_idle`, heap/roots kept, garbage collected later) -> `FAILED`/`CANCELLED`; from a host fn of the task's own slice it stops the slice when that fn returns. No thread affinity: slices may run on different threads, one at a time (no locking) |
| `value_get_child(v, key, &err)` / `value_get_length(v, &err)` / `value_dup_variant_name(v, &err)` / `value_new_from_variant(s, type_name, gvariant, &err)` | 0.25.1: a part as its own root (tuple/array index "0", struct or sum-payload field name or position, map key), count (-1 + ARGS if none), sum/enum variant name, a value from its GVariant form without a call (type must appear in a callable/host fn signature, else NOT_FOUND) |
| signal `output(text, is_error)` | routes print/printerr/write/write_err while connected |

Marshalling: i64/int/iN/u8..u32 -> `G_TYPE_INT64` (GVariant x/i/n/y/q/u), u64 -> `G_TYPE_UINT64` (t), f64/f32 -> `G_TYPE_DOUBLE` (d), bool (b), str (s), `[str]` -> `G_TYPE_STRV` (as), Tallow enum -> variant name string (s), GIR enum -> int64 (i), `()` and `none` -> unset GValue, `?T` -> T or unset (mT); everything else as `G_TYPE_VARIANT`: `[T]` aT, `{str: T}` a{sT}, `{i64: T}` a{xT}, tuples (..), structs a{sv} by field name, sums (sv) = (variant name, a{sv} fields). Handles, functions: only as `TallowSuetValue`. Call result: unset `result` -> plain or TallowSuetValue; pre-init `G_TYPE_VARIANT` / `TALLOW_TYPE_SUET_VALUE` / other GType (transformed) to choose. Args accept plain, GVariant of the form, or a TallowSuetValue of the same type. Host-function args: plain or GVariant. Host error: `! GError` extern -> error value (domain/code kept); otherwise the call returns the host's GError. A host function calling back into the same TallowSuet -> `BUSY`.

