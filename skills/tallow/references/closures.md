# Closures, partial application, pipelines (0.5.0)

```tallow
let doubled = sizes |> L.map(scale(2.0, _));          /* |> inserts the first arg; _ makes a closure */
xs |> L.each(\x -> print("${x}"));                     /* no captures: bare static fn */
button.clicked.connect(\[weak label, greeting, var count = 0](btn) {
	count += 1;
	match label.upgrade() { some l => l.set_text("${greeting} ${count}"), none => {} };
});
```

| Capture | Effect |
|---------|--------|
| `x` | copy: `g_strdup` / `g_object_ref`, released by the generated destroy notify |
| `move x` | ownership moves into the env |
| `weak x` | `GWeakRef`; `x.upgrade()` is `?T` |
| `var x = init` | closure-owned mutable state |
| outer `var` by reference | only for non-escaping callbacks (GIR `scope call`), else E0606 |

Lowering: `TlwLambdaNEnv` struct, `tlw_lambdaN` body, `tlw_lambdaN_env_free(gpointer, GClosure *)` with the exact notify signature (no function-pointer casts), `g_signal_connect_data(...)`. `scope call` envs live on the stack.
