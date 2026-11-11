# Errors

| Tallow | C |
|--------|---|
| `fn f(a: A) -> own T ! GError` | `T *f(A a, GError **error)` — NULL on failure |
| `fn f(a: A) ! GError` | `gboolean f(A a, GError **error)` |
| `fn f(a: A) -> i64 ! GError` | `gboolean f(A a, gint64 *out_result, GError **error)` |

```tallow
fn port(s: str) -> i64 ! GError {
	let n = s.parse_i64() ?? 0;
	if n < 1 || n > 65535 {
		fail("bad port: ${s}");          /* TLW_ERROR / TLW_ERROR_FAILED */
	}
	return n;
}
fn pair(a: str, b: str) -> own str ! GError {
	return "${port(a)?}:${port(b)?}";    /* ? propagates, cleanup automatic */
}
fn main() -> int {
	match pair("80", "x") {
		ok v  => print(v),
		err e => { printerr(e.message); return 1; }
	}
	return 0;
}
```

- `?` only inside `! GError` functions (E0415), only on fallible calls (E0417).
- A fallible call needs `?` or an ok/err `match` (E0416). A tuple result destructures in its arm: `ok (a, b) =>` (names or `_`, owned elements taken over; 0.13.4).
- `err e` owns the error; `fail(e)` passes it on; `err _` frees it. `e.message`, `e.code`.
- `fn main() ! GError` reports `prog: error: msg` and exits 1.
