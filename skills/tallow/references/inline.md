# Inline blocks

## inline c (0.1.0)

```tallow
popcount :: u64 -> u32
popcount(x) = inline c (x) -> u32 {
	return (guint32)__builtin_popcountll(x);
}
hostname :: () -> own str
hostname() = inline c () -> own str {
	return g_strdup(g_get_host_name());
}
```
- `inline c (names) -> T { body }` is an expression. Bindings are plain local names (E0701) passed as parameters; `return` gives the value.
- The body is wrapped in a `static inline` function (never pasted raw) with `#line` mapping into the `.tlw`; `--no-line` turns that off.
- `-> own T` promises a fresh allocation; the checker trusts the boundary and does not look inside.
- Need a header? `extern include "x.h";` at the top level.

## inline lua / inline bash (0.10.0, tallow only)

```tallow
uses lua;                                    /* required for inline lua (E0806) */
let counts = inline lua (text) -> own {str: i64} {
	local t = {}
	for w in text:gmatch("%a+") do t[w] = (t[w] or 0) + 1 end
	return t
}?;                                          /* fallible like a call: ? or match */
let n = inline bash (dir) -> i64 { ls -1 "$1" | wc -l }?;
```
- Lua types: bool, ints, f64, str, [str]/[i64]/[f64], {str: str}/{str: i64}, (); bash: scalars/str in, stdout → str/int/f64/bool/[str] lines/() out (E0703 otherwise).
- Errors (Lua error, wrong shape, bad parse, nonzero exit) are TLW_ERROR_INLINE/COMMAND, never crashes.
- Lua flavour fixed at tallow build: `LUA=auto|puc|jit|none` (E0807 when none); one lua_State per program; `tallow build` links it.
- bash args are `$1..` (separate argv entries, never spliced).
