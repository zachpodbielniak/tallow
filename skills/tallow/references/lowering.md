# Lowering (what C each construct becomes)

Authoritative table: `docs/reference/lowering.org`; every row is pinned by a golden in `tests/corpus/lowering/`. Ask the compiler with `tallow explain FILE -l LINE`  or read `tallow render --no-line`.

| Tallow | C |
|--------|---|
| `i64 u8 f64 bool int` | `gint64 guint8 gdouble gboolean gint` |
| `own str` / `borrow str` | `g_autofree gchar *` / `const gchar *` |
| `?i64` / `?Foo` | `TlwOptI64 {has,val}` / nullable `Foo *` |
| `T` into a `?i64` slot (return, let, arg, field, element, arm) | implicit `some`: `tlw_opt_i64_some(n)` |
| `[str]` / `[i64]` / `{str: V}` | `GPtrArray *` (g_free) / `GArray *` / `GHashTable *` |
| `struct P {..}` | `typedef struct _P P;` + `p_new(fields...)` + `p_free` + `G_DEFINE_AUTOPTR_CLEANUP_FUNC` |
| `type T = A {..} \| B` | `TTag` enum + `struct _T { TTag tag; union {..} u; }` + `t_new_a(..)`, `t_new_b()`, `t_free` |
| `type C = R \| G` | `typedef enum { C_R, C_G } C;` |
| `let x = f()` (own) | `g_autoptr(T) x = NULL;` hoisted; `x = f();` |
| `return x` (own local) | `return g_steal_pointer(&x);` |
| `g(f())`, g borrows | `{ g_autofree .. tlw_t0 = NULL; g((tlw_t0 = f())); }` |
| `"${a} ${n}"` | `g_strdup_printf("%s %" G_GINT64_FORMAT, a, (gint64)(n))` |
| `x ?? d` | `(x != NULL ? x : d)` / `tlw_c0 = x; (tlw_c0.has ? tlw_c0.val : d)` |
| `v = f()?` | `tlw_r0 = f(&tlw_err); if (tlw_err != NULL) { g_propagate_error(error, tlw_err); return NULL; }` |
| `match f() { ok v => .., err e => .. }` | `if ((tlw_err == NULL)) {..} else { g_autoptr(GError) e = g_steal_pointer(&tlw_err); .. }` |
| `fail("m")` | `g_set_error_literal(error, TLW_ERROR, TLW_ERROR_FAILED, "m"); return NULL;` |
| `match s { A {x} => .., B => .. }` | `if (((s)->tag == T_A)) { x = (s)->u.a.x; .. } else { .. }` |
| guard `A {x} if x > 0` | `((s)->tag == T_A && ((void)(x = ..), TRUE) && ((x > 0)))` |
| `xs[i]` | `g_ptr_array_index(xs, tlw_index(i, xs->len))` |
| `take(p)` / `replace(p, v)` (0.25.0) | `tmp = v_or_empty; ((T *)tlw_replace_ptr(&slot, tmp))` |
| `move t` (owning tuple, 0.25.0) | `tlw_tupleN_steal(&t)` |
| `for x in xs` | `for (tlw_i0 = 0; tlw_i0 < xs->len; tlw_i0++) { x = ..; }` |
| `for k, v in m` | `GHashTableIter` loop (hash order; use `m.keys()` for sorted) |
| `for i in a..b` | `tlw_end0 = b; for (i = a; i < tlw_end0; i++)` |
| `s[i..j]` | `tlw_str_slice(s, i, j)` |
| `a == b` (str) | `tlw_str_eq(a, b)` |
| `uuid".."`, `a == b` / `a < b` (uuid, 0.39) | `(TlwUuid){ { 0x01, 0x7f, .. } }` (a `TlwUuid` compound literal of the 16 bytes, read at compile time) / `tlw_uuid_eq(a, b)` / `(tlw_uuid_cmp(a, b) < 0)`; `${id}` `%s` of a `tlw_uuid_to_str` temp; `{uuid: V}` `tlw_uuid_map_new`, keys `tlw_uuid_box(k)`, lookups `&k`, `keys()` `tlw_map_uuid_keys_sorted` |
| `inline c (x) -> u32 {..}` | `static inline guint32 tlw_inline_c0(guint64 x)` + `#line` |
| top-level `inline c { defs }` (0.28) | the C pasted after the declarations, before the functions |
| `@gtype(boxed, refcounted) struct T` (0.28) | `gint tlw_ref_count` member, `t_ref` / `t_unref` (+ `t_finalize` hook), `G_DEFINE_BOXED_TYPE(T, t, t_ref, t_unref)` |
| `unit m;`, `f64<m/s>`, `5.0<m>` (0.30) | nothing / `gdouble` / `5.0`: units are erased; `v as f64` is `((gdouble)(v))`; generic instances get the unit in the name (`twice__f64_u__m_1`); a unit-generic `fn sq<u>(..)` (0.35) is one C function `sq` for every unit; `unit km = 1000 * m;` nothing, `d.to<km>()` `(d / 1000.0)` (0.35) |
| `fn main(args: [str]) -> int` | `gint tlw_user_main(GPtrArray *args)` + C `main` |
| clauses `f(P1) = a` / `f(P2) = b` | one fn; body `if (cond P1) { return a; } else if .. else { return b; }` |
| guard `\| g = v` | arm guard `cond && (g)`; `otherwise` = unguarded arm |
| `where s = e` | arm-local `s`, assigned before the value |
| `match (a, b)` | elements evaluated once; conjunction of column tests |
| `x \|> f(a)` | `f(x, a)` |
| `Tree<i64>` of `type Tree<a>` (0.15) | an ordinary sum `Tree__i64` (`tree__i64_new_node`, `tree__i64_free`); the generic emits nothing |
| `a ** b` (0.15) | `pow(a, b)` / `tlw_pow_i64(a, b)` |
| `1 << 62`, `1000000 * 1000000` (i64 literals) | `((gint64)1 << 62)`: the left literal is widened so C does not compute in `int` |
| `~0 << 40` (negative literal shifted left) | `((gint64)((guint64)(~0) << 40))`: the signed shift is undefined in C |
| `if a == b`, `while a == b`, one-`==` match arm | `if (a == b)`: one pair of parentheses (clang's `-Wparentheses-equality`); any other condition keeps its own |
| `a + b` with `impl Add for T` (0.15) | `t_add(a, b)`; `a < b` → `(t_cmp(a, b) < 0)` |
| `requires e` (0.15) | prologue `if (TLW_CONTRACTS && tlw_contract_begin() && !tlw_contract_end(e)) { tlw_contract_failed("requires", "f.tlw:3", "e"); }` (begin is FALSE inside another clause: calls a clause makes are unchecked, 0.32.3; a clause needing statements first, e.g. `??` or a call behind `&&`/`||`, runs them inside `if (TLW_CONTRACTS && tlw_contract_begin()) { decls; pre; if (!tlw_contract_end(e)) .. }`, 0.34) |
| `ensures e` (0.15) | wrapper `f` around `static f__body`; `tlw_result` checked, returned; params only the clauses read get `(void)p;` in `f__body` (0.32.3); a dict generic passes its `tlw_dict_a` vtables on to `f__body` (0.35.2) |
| `?P == ?P` with `impl Eq`/`Ord` (0.34) | `((a == NULL \|\| b == NULL) ? (a == b) : p_eq(a, b))`; `!=` negates; Ord: `(v_cmp(a, b) == 0)` |
| `old(e)` in `ensures` (0.34) | wrapper declares `tlw_old_` (str: `g_autofree`, `g_strdup`), fills it inside `if (TLW_CONTRACTS && tlw_contract_begin()) { ..; (void)tlw_contract_end(TRUE); }` after `requires`, before the body call |
| `forall x in xs: p` / `exists i in a..b: p` (0.34, clauses only) | `gboolean tlw_qN` + a `for` loop that breaks at the deciding element, all inside `if (TLW_CONTRACTS && tlw_contract_begin()) { ..; if (!tlw_contract_end(tlw_qN)) tlw_contract_failed(..); }` |
| `while c invariant i` (0.15) | `for (;;) { <check i>; if (!(c)) break; .. }` |
| `unsafe { s }`, `unsafe fn f(..)` (0.17) | the same C as `{ s }` / `fn f(..)`: unsafe only switches off borrow errors; calling an `unsafe fn` needs an unsafe context (E0620) |
| `-> borrow(a, b) T` (0.17) | the same C as `-> T`: names the parameters a borrowed result points into (checked only) |
| `return f(a)` inside `f` (0.15) | body `tlw_tail: { .. }`; `{ T tlw_tc0 = a; p = tlw_tc0; } goto tlw_tail;` |
| `Gio.File.new_for_path(p)` (GIR, tallow) | `g_file_new_for_path(p)`; parent-typed ctors cast: `(GtkWindow *)gtk_window_new()` |
| `let f = <GIR own>` | `GFile *f __attribute__((cleanup(tlw_cleanup_GFile))) = NULL;` + one static cleanup helper |
| `f.method()` inherited / iface | `g_file_..(f)` with the receiver cast to the declaring type |
| `.directory` / flags `.a \| .b` | `G_FILE_TYPE_DIRECTORY` / `A \| B` |
| `uses fs("/tmp"), net;` in main's module (0.18) | before `main`: `static const gchar *const tlw_caps[] = { "fs:/tmp", "net", NULL };`; first in `main`: `tlw_caps_apply(tlw_caps);` (fn `uses` clauses: no C) |
| `@gtype type E = A \| B;` / `@gerror type E = ..;` / `@gtype(final, opaque)` (0.27) | GEnum `x_get_type` + `PFX_TYPE_E` / `PFX_E` + `x_quark` (G_DEFINE_QUARK) / `G_DECLARE_FINAL_TYPE` + static `x__new`; field defaults → hidden `tlw_init_X` from `_init`; `@internal` → static; `@error_result(-1)` → scalar returned, -1 on error (gir.md) |
| any program with `--reloadable` (0.21) | `static R f__rl(..)` + thunk `R f(..) { return tlw_reload_fns.f(..); }`; `static struct { R (*f)(A); } tlw_reload_fns`; `x_get_type` spelled out with `tlw_reload_adopt_type("X", layout)` / `tlw_reload_mark_type`; exported `tlw_reload_info()` (`TlwReloadFn` / `TlwReloadType` rows). Without the flag: unchanged |
| a module the root imports (0.41.0) | `static`: functions (`static G_GNUC_UNUSED` protos), constants, struct/sum `_new`/`_free`, impl vtables, `x_quark`, `@gtype` enum `x_get_type`; left out of `-H` with the autoptr / `#define` lines that call them. Renders that import one module link together; only the root's functions are external. Not GIR, not `--reloadable`. An imported `@gtype` class, boxed type or interface keeps an external `x_get_type`, an imported `@state` its `tlw_state_cell` and accessors (links once). `--export-imports` keeps imported C external (libtallow-suet uses it) |
| `@state struct State {..}` + `fn state_init() -> own State` (0.29) | `static const gchar tlw_state_layout[]` (structural fingerprint), `static TlwStateCell tlw_state_own` + exported `TlwStateCell *tlw_state_cell` (a host repoints it), `State *state_get(void)` → `tlw_state_cell_get(cell, layout, tlw_state_init, free)`, `void state_set(State *)` → `tlw_state_cell_set(.., sizeof(State), ..)` (same layout: contents swapped, address kept) |
| `@migrate pure fn m(old: own V1) -> own State [! GError]` + `--reloadable` (0.29) | `static gpointer tlw_state_migrateN(gpointer old, GError **error)` → `m__rl((V1 *)old[, error])`; `TlwReloadMigration` rows `{ "m", "<V1 layout>", wrapper }`; `static const TlwReloadState tlw_reload_state = { name, layout, decl, free, n, rows }` as `TlwReloadInfo`'s last member (`TLW_RELOAD_ABI` 2; `NULL` without @state) |

Generated code: gnu89, decls hoisted, tabs, zero warnings under `-Wall -Wextra -Wshadow -Wcast-function-type -Wdeclaration-after-statement`. Names: module prefix (`module a.b` → `a_b_fn`, `AB` type prefix); reserved C names get `_` (`index` → `index_`); shadowed locals get `_2`.
