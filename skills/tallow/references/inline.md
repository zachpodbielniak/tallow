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

## inline lua / inline bash (0.10.0)

```tallow
uses lua;
counts :: borrow str -> own {str: i64}
counts(text) = inline lua (text) -> own {str: i64} {
	local t = {}
	for w in text:gmatch("%a+") do t[w] = (t[w] or 0) + 1 end
	return t
}
let n = inline bash (dir) -> i64 { ls "${1}" | wc -l };
```
Lua flavour is chosen at build time (`make LUA=puc|jit`, default auto). Marshaling is generated from the boundary types; mismatches are `TLW_ERROR_INLINE` errors. bash gets bindings as `$1..` (never spliced) and its stdout is parsed into the declared type. Unknown languages are E0702.
