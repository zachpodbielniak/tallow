# Closures, partial application, pipelines (tallow 0.5)

```tallow
fn apply(f: fn(i64) -> i64, x: i64) -> i64 { return f(x); }
apply(\x -> x + 1, 41);                    /* param types from fn(i64) -> i64 */
apply(double, 21);                         /* named fn as a value (trampoline) */
apply(scale(3, _), 5);                     /* partial application: captures 3 */
4 |> scale(_, 5);                          /* |> fills the hole */
fn greeter(g: str) -> own fn(str) -> own str { return \[g](n) -> "${g}, ${n}"; }
fn counter() -> own fn() -> i64 { return \[var n = 0]() { n += 1; return n; }; }
```

| Capture | Effect |
|---------|--------|
| `x`, `x = e` | copy made at creation: scalar value, `g_strdup`, `g_object_ref`, `tlw_closure_ref`; fresh values move in; other pointers need `move` (E0601) |
| `move x` | ownership moves into the env; later use of `x` is E0604 |
| `var x = init` | closure-owned mutable state |
| `weak x` | `GWeakRef` (GObjects only, E0607); read with `x.upgrade()` → `?T` |

Fn types: params borrow unless `own`; a pointer result is owned unless `-> borrow R`.
Rules: a lambda sees only params, captures and module names (E0609). Untyped params need an expected `fn(...)` type, an annotation `\(x: i64) -> ..`, or a partial's callee (E0406). Result type = expected, else the first `return`. A closure cannot move a capture out (E0605). Block lambdas cannot annotate the result (`-> T {` is not syntax); they infer it. `! GError` functions are not values yet (E0209). In `::` signatures parenthesize fn types: `(fn(i64) -> i64) -> i64`.

Pure function types (0.17): `pure fn(A) -> R` is callable from `pure` code; a lambda written where one is expected is checked as pure (read-only captures); `pure fn` coerces to `fn`, never back (E0612). Pure functions may also call their own plain `fn` params; pure callers must pass pure functions there (E0612). See language.md "Pure functions".

Lowering: `fn(..)` / `pure fn(..)` = `TlwClosure *` (refcounted, runtime `tlw-closure.h`); lambda = `static R tlw_lambdaN_(gpointer tlw_env_p, ..)` + `TlwLambdaNEnv` + `tlw_lambdaN__env_free`; call = `((R (*)(gpointer, A))(f)->fn)((f)->env, a)`; (0.46) a borrowed callee (parameter, field, element, borrowing local) or `var` capture that is not a `pure fn` is first held with `tlw_closure_ref` in a `g_autoptr`. `f.ref()` = an owned reference to the same closure.

Signals: `obj.sig.connect(\(o, args..) { .. })` or a named fn; handler type `fn(Receiver, params) -> R` from GIR (`close-request` → `close_request`); returns handler id `u64`. A handler typed for a parent class/interface fits a subclass signal (`fn(Animal, str)` on a Dog, 0.13.4). GIR callback params take fn values the same way (0.14: `GLib.idle_add(0, \() { .. })`, see gir.md). Signals with results: `let a = x.ask.emit(q);` (0.14; `?T` for pointers, none without handlers). `@gtype` classes have `x.notify.connect(\(o, property) { .. })` (property name as str; emitting it is E0209). `\[var x]` without `= e` is one E0201. Lowering: typed trampoline `tlw_signal_tramp<N>` + `g_signal_connect_data(.., tlw_signal_closure_notify, 0)`. `app.run(args)` for GApplication subclasses.
