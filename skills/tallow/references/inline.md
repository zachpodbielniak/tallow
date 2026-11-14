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

## Top-level inline c (0.28)

```tallow
@internal
fn total(xs: [i64]) -> i64 { .. }

inline c {
gboolean
edge_sum_strv(const gchar * const *words, gint64 *out)
{ .. *out = edge_total(xs); return TRUE; }
}
```
- An item: the C is pasted after every type, prototype and constant (before the functions), with `#line`. It calls module functions by C name (`@internal` = static, prototype already there) and reads structs directly.
- For exported functions Tallow cannot declare (out params, C arrays, function pointers, GValues). Not in `-H`/`--public-header`/`--gir`: declare them in a hand-written header. suet refuses it. `inline lua`/`bash` at top level: E0201.

## inline lua / inline bash (0.10.0)

```tallow
uses lua;                                    /* required for inline lua (E0806) */
let counts = inline lua (text) -> own {str: i64} {
	local t = {}
	for w in text:gmatch("%a+") do t[w] = (t[w] or 0) + 1 end
	return t
}?;                                          /* fallible like a call: ? or match */
let n = inline bash (dir) -> i64 { ls -1 "$1" | wc -l }?;
```
- Lua types: bool, ints, f64, str, [str]/[i64]/[f64], {str: str}/{str: i64}, (); bash: scalars/str in, stdout → str/int/f64/bool/[str] lines/() out (E0703 otherwise); numbers are read whole and range-checked (out of range, spaces, 1e999 → the block's GError; 0.32.2).
- Errors (Lua error, wrong shape, bad parse, nonzero exit) are TLW_ERROR_INLINE/COMMAND, never crashes.
- Lua flavour fixed at tallow build: `LUA=auto|puc|jit|none` (E0807 when none); one lua_State per program; `tallow build` links it.
- bash args are `$1..` (separate argv entries, never spliced).

## Lua host: tallow.lua and @lua (0.16.0)

```tallow
uses lua;
import tallow.lua as Lua;

@lua("app.notify")                          /* Lua calls app.notify(msg) in every state */
fn notify(msg: str) { print("[${Lua.current_name()}] ${msg}"); }

let st = Lua.new("plugin-a");               /* own LuaState: separate globals, libs open, exports installed */
st.dofile(path)?;                           /* also st.dostring(code, chunkname)? */
st.remove(["os.execute", "io"]);            /* sandbox: drop globals (dotted ok) */
if st.has_function("on_track") {
	inline lua in st (title) -> () { on_track(title) }?;   /* run in that state */
}
```
- `@lua` params/result: same types as inline lua (E0808 otherwise; also bad/duplicate name, async/generic/lambda). A wrong Lua argument or the fn's GError → Lua error, no leak.
- `inline lua in X`: X must be a `LuaState` name (E0809); not passed to the chunk; chunk cached per state.
- Shared `inline lua` state also has the exports and is named "main". `Lua.current_name()` = calling state's name.
- C: `TlwLua { lua_State *L; gchar *name; }`, `tlw_lua_exportN(lua_State *)`, `tlw_lua_install_exports(L)`.
