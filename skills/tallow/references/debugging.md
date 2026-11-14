# Debugging Tallow programs (tallow 0.19)

Needs `gdb` (Fedora package `gdb`). Full docs: `docs/compiler/debugging.org`.

## gdb by hand

```bash
tallow build -g prog.tlw -o prog     # #line before every C line, -O0 -g3; prog.c kept beside it
gdb ./prog
(gdb) break prog.tlw:12              # .tlw lines; `break take` works on Tallow fn names in the root module
(gdb) run
(gdb) next / step / finish / info locals / print shape
```
- `tallow render -g` gives the same C without building; `--no-line` turns every `#line` off (`-g` too).
- C local names: Tallow name, `name_` for a C keyword, `name_2`.. for a shadowing `let`, `NAME_owned` for an `own` parameter; `tlw_*` are compiler temporaries; lambda captures live in `tlw_env->x`. Root-module `main` is `tlw_user_main`; other functions are `prefix_name`.

## Pretty-printers (`src/gdb/tallow_gdb.py`)

| Tallow | Printed |
|--------|---------|
| sum `Rect { w, h }` | `Rect = {w = 2, h = 3}`, fieldless `Empty` |
| tuple | `(7, "seven")` |
| `?i64` etc. | `some(4)` / `none` |
| `fn(..)` value | `<lambda at prog.tlw:36> = {k = 5}` (captures) |
| `BigInt` / `Rational` / `BigFloat` | decimal / `n/d` / value at its precision |

They are embedded in libtallow-rt's `.debug_gdb_scripts` (every program links them, `tlw-gdb.h` anchor); gdb loads them once the program is on the auto-load safe path: `add-auto-load-safe-path ~/src` in `~/.config/gdb/gdbinit`. Or `source $(DATADIR)/tallow/gdb/tallow_gdb.py` (installed by `make install`). Read-only: no inferior calls, work on cores.

## tallow dap (`tallow-dap`)

DAP on stdio over `gdb --interpreter=mi3`. `launch {program: "x.tlw", args, cwd, stopOnEntry, gdb}` checks the program in process (C→Tallow name map), runs `tallow build -g` into a temp dir, starts gdb on a pty (program output → `output` events). 0.34: C deps for the build from `tallow dap --c-include DIR --pkg NAME --cflags F --libs F` and/or launch keys `include` (str or list), `uses` (str or list), `cflags`, `libs` (tallow.yaml names; relative to `cwd`; restart `arguments` replace them) — no `CPATH` hack. Test `/debug/dap-cdeps`. Supports initialize, launch, setBreakpoints (`.tlw` lines), setFunctionBreakpoints (Tallow names), setExceptionBreakpoints (none), configurationDone, threads, stackTrace (Tallow fn names, stops at C `main`), scopes, variables, continue, next, stepIn, stepOut, pause, evaluate (Tallow local + `.field`/`[i]`, else C; `-exec CMD` for gdb), terminate, disconnect; 0.33: restart (interrupt/kill quietly, `dap_compile` again so an edited source rebuilds, `-file-exec-and-symbols`, same breakpoints, `-exec-run`; `arguments` replaces args/stopOnEntry), setVariable (frame local by Tallow name via a varobj, or a child of a shown variable; `true`/`false`/`none` → 1/0/0, string literal → `g_strdup`), completions (locals by Tallow name, functions, fields after `x.` via `-var-list-children`), loadedSources (every `.tlw` the in-process check loaded). Test `/debug/dap-extras`.

Locals: Tallow names and types (`own Shape`, `?i64`, `own [str]`), temporaries hidden, `x (shadowed)` for an older binding, `own` params once, lambda captures as locals, `bool` as true/false, NULL as `none` (`?T`) or `(empty)` (moved-out/unset owner), arrays as `N items` expanding to `[i]`.

Emacs: `editors/emacs/tallow-mode.el` (0.33: major mode, fmt-exact indentation, compilation rules, eglot `(tallow-mode . ("tallow" "lsp"))`) and `ob-tallow.el` (Org blocks via `tallow run --backend=suet`); docs/getting-started/emacs.org; `make test-emacs`. dape:
```elisp
(add-to-list 'dape-configs
             `(tallow modes (tallow-mode) command "tallow" command-args ("dap")
                      :type "tallow" :request "launch" :cwd dape-cwd
                      :program dape-buffer-default :args [] :stopOnEntry nil))
```

### suet mode: time travel (0.32)

`launch {backend: "suet", program, args, cwd, stopOnEntry, record: "out.trace", snapshotInterval: 10000, snapshotBudget: 64}` or `{replay: "run.trace"}` (post-mortem, program optional). `tallow dap` execs `tallow-suet dap`; no gcc, no gdb. Adds `stepBack` (last statement of another line, this frame or outer) and `reverseContinue` (last breakpoint, else start: reason `entry`); `capabilities` event `supportsStepBack` after launch. End of run = a stop (`exited`/`exception`), continuing from it ends the session; output shown once. Locals from bytecode debug tables (Tallow names/types, `x (shadowed)`), structs/sums/tuples/arrays/maps expand; `evaluate` = paths only (`x.f`, `x.0`, `x[1]`, `m["k"]`); no conditions. Docs: `docs/compiler/debugging.org#suet`.

```elisp
(add-to-list 'dape-configs
             `(tallow-suet modes (tallow-mode) command "tallow" command-args ("dap")
                           :type "tallow" :request "launch" :backend "suet" :cwd dape-cwd
                           :program dape-buffer-default :args [] :record "/tmp/last.trace"))
(add-to-list 'dape-configs
             `(tallow-replay modes (tallow-mode) command "tallow" command-args ("dap")
                             :type "tallow" :request "launch" :cwd dape-cwd :replay "/tmp/last.trace"))
```

Tests: `tests/test-debug.c` on `tests/debug/` (printers golden `tests/debug/printers.out`, a scripted DAP session; skipped without gdb) and `/debug/dap-suet`, `/debug/dap-suet-replay` (suet time travel; skipped without tallow-suet).
