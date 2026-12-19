# Tallow language reference (condensed)

Source of truth: `docs/language/*.org` in the tallow tree. Versions: features marked (0.x) need that release.

| Release | Adds |
|---------|------|
| 0.1.0, 0.2.0 | the core language (built by tallow0, retired in 0.11); self-hosted `tallow` in 0.2 |
| 0.3.0, 0.4.0 | GIR imports, `.h`/`.gir` emission, `tallow explain`; flow ownership (`move`, use-after-move) |
| 0.5.0 | clauses, guards, `where`, lambdas, `|>`, `_` partials, tuples, generics, `pure fn` |
| 0.6.0 | `iface`/`impl`, `@gtype`, `@prop`, `@signal`, `@specialize` |
| 0.7.0 | `async`/`await`, `block` |
| 0.8.0 | `$(...)`, pipelines, globs, heredocs, `tallow run`, `test` blocks |
| 0.9.0, 0.10.0 | `tallow fmt`, `tallow-lsp`; `inline lua`, `inline bash` |
| 0.12.0 | libtallow-1.0 (embedding, see embedding.md); GIR `GLib.PtrArray` of utf8 ↔ `[str]`, throwing GIR scalar results |
| 0.15.0 | tail calls + `@tailrec`, generic sums `type T<a>`, `**`, operator ifaces (`tallow.ops`), `tallow.math`, `tallow.num` (GMP/MPFR), `uses pkg`, contracts + `tallow verify`, `prop` tests |
| 0.16.0 | `tallow.lua` (`LuaState` per plugin), `inline lua in st`, `@lua("a.b")` functions Lua calls back |
| 0.17.0 | `pure fn(..)` types, `own` params changeable in pure code, the borrow checker (E0613–E0620), `unsafe { }` / `unsafe fn`, `-> borrow(a, b) T`, `tallow explain CODE` |
| 0.18.0 | capabilities: `uses fs("/tmp"), net, exec, env;` checked through calls; `main` sandboxed (Landlock + seccomp); `tallow check --caps` |
| 0.19.0 | debugging: `tallow build -g`, gdb pretty-printers in libtallow-rt, `tallow dap` ([debugging.md](debugging.md)) |
| 0.20.0 | projects: `tallow.yaml`, `tallow new`, `tallow list-packages` |
| 0.21.0 | hot reload: `--reloadable`, `TallowModule` reload, `tallow run --watch` |
| 0.22.0 | suet: the bytecode VM (`tallow run --backend=suet`, `tallow repl`, `libtallow-suet`; see suet.md), held to a program's `uses`; borrowck: `own` params holding borrows hand them on and count in elision, `-> borrow(a, b) own T` |
| 0.37.0 | `sandbox_apply_within(caps: [str]) -> bool`: apply a run-time part of the deferred set |
| 0.39.0 | `uuid`: by-value type, `uuid"..."` literal (E0109), `uuid_new()` / `uuid_v7()`, `uuid_parse()`, `uuid_v7_from()`, `{uuid: V}` |
| 0.24.0 | deferred sandbox: `uses sandbox(deferred);` + `sandbox_apply()` / `sandbox_decline(r)` / `sandbox_active()` (E1005, E1006) |
| 0.27.0 | library APIs from `@gtype` (gir.md): `@gtype` enums, `@gerror` domains, `opaque` / `private_new`, field defaults, `@prop(readonly)`, accessor overrides, `notify.emit("p")`, `@internal`, `@error_result(v)`, doc comments, `--public-header` |
| 0.28.0 | `@gtype(boxed, refcounted)` (ref/unref, finalize hook; gir.md), top-level `inline c { .. }` (inline.md); libtallow-suet written in Tallow |
| 0.29.0 | reload state: `@state struct` + `<snake>_get()` / `<snake>_set(v)` (needs `fn <snake>_init() -> own T`), `@migrate pure fn m(old: own StateV1) -> own State` run by a hot reload when the state's layout changed (E1401–E1409) |
| 0.30.0 | units of measure: `unit m;`, `f64<m/s>`, `5.0<m>`, `tallow.units` (E1101–E1110) |
| 0.40.0 | safe by default: newtypes, `@private` / `@secret` / `@point`, `.expect("why")`, W17xx warnings, overflow panics, `--strict`, `@critical` ([safety.md](safety.md)); tallow.time, encoding, crypto, json, uri, email, money ([std.md](std.md)) |
| 0.25.0 | purity follows bindings into params (match/for/let), GObjects read-only in pure code unless made there; `own` params assignable; `@changes(b)`; pure `Buf`; `take(p)` / `replace(p, v)`; `move t` of owning tuples; `s[i]` O(i) |

## Lexical

`/* */` comments only (`//` is E0101). Tabs. `#!` first line allowed. Literals: `42 1_000 0xff 0b101 3.5 1e9 'c' "s"`. Escapes `\n \t \r \0 \\ \" \' \$ \{ \} \xHH`. Interpolation `"${expr}"`, `"${expr:spec}"` with spec `[<>]?0?width(.prec)?[xXoefgd]?`.

## Items

```tallow
module app.util prefix "au";       /* optional; must match path app/util.tlw */
import app.model;                   /* unqualified + model.x */
import app.io as IO;                /* IO.x only: IO.Val, IO.VStr { s = .. }, IO.VStr { s } =>, v is IO.VNone */
extern include "math.h";
extern fn c_sqrt(x: f64) -> f64 = "sqrt";
extern type Buf2 = "GString" free "tlw_buf_free";
let LIMIT = 10;                     /* constant: literal only */
struct Point { x: f64, y: f64, name: own str }
type Shape = | Circle { r: f64 } | Rect { w: f64, h: f64 };
type Color = Red | Green | Blue;    /* C enum */
fn area(s: Shape) -> f64 { ... }
scale :: f64 -> f64 -> f64          /* signature = public API */
scale(k, x) = k * x
host :: () -> own str               /* () -> R: no params */
host() { return "h".dup(); }
```

## Types

`i8..i64 u8..u64 int f32 f64 bool str uuid ?T [T] {str: V} {i64: V} {uuid: V}`, structs, sums, extern types, `GError`. Pointer types: `str`, arrays, maps, structs, sums with payloads, externs, `GError`. Qualifiers: `own T`, `borrow T`, `?T` (any order). No implicit numeric conversion: `n as i64`. Literals adopt the context's type (default `i64`).

`uuid` (0.39): RFC 9562, 16 bytes by value (C `TlwUuid`, nothing to free; nil is `uuid"00000000-0000-0000-0000-000000000000"`; every binding has a value, so never nil by default). Literal `uuid"017f22e2-79b0-7cc3-98c4-dc0c0c07398f"` checked at compile time (36 bytes, `-` at 8/13/18/23, hex either case; else E0109 naming the first bad byte, non-ASCII as `\xhh`). `== != < <= > >=` by unsigned bytes (= text order); `${id}` always lowercase canonical (a spec is E0208); `?uuid` = `TlwOptUuid`; `[uuid]`, struct fields, `{uuid: V}` (equal bytes = one key, `keys()` byte order). suet holds it as its lowercase text. `uuid_new()` makes a version 7 UUID and always will; `uuid_v7()` is the explicit name (later versions get only theirs: `uuid_v4()`, ...). No capability; increasing within a process. `id.version()`, `id.variant()` (7 and 2 for v7), `id.bytes()` (`own [u8]`, 16), `id.unix_ts_ms()` (`?i64`, none unless v7). `uuid_parse(s) -> uuid ! GError` (strict, as a literal; `TLW_UUID_ERROR` codes 0 length, 1 hyphen, 2 digit). `uuid_v7_from(unix_ts_ms, rand: [u8])`: deterministic v7 from a ms (0 to 2^48 - 1) and 10 bytes, version/variant bits set; else panics (RFC 9562 A.6). A v7 id shows when it was made (48-bit Unix ms up front): fine for keys and log ids, but a value that must not reveal a time (a public token) should use v4 once it exists. Not yet (E0209): `@prop`, `@gtype(boxed)` field, `async fn` result, `prop` parameter of type `uuid`; `tallow fuzz`/`verify` skip functions taking one; no arithmetic or `as`; on suet a user `extern fn` cannot take one. Docs: docs/language/types.org#uuid.

## Statements

```tallow
let a = 1; var b: i64 = 2; b += a;
if c { } else if d { } else { }
while c { break; continue; }
for x in xs { }  for i, x in xs { }  for k, v in m { }  for i in 0..n { }  for c in s { } /* bytes */
return v;
```
No parentheses around conditions; braces always. No ternary: use `match`.

## Expressions

Precedence low→high: `??` · `|>` (tallow 0.5: `x |> f(a)` = `f(x, a)`) · `||` · `&&` · comparisons · `|` · `^` · `&` · `<< >>` · `+ -` · `* / %` · prefix `- ! ~`, `some e`, `e as T`, `e is V` · postfix call, `.f`, `.m()`, `[i]`, `[i..j]`, `?`.
Struct literal `P { x = 1.0, y, name = "n" }` (shorthand `y` = `y = y`); not allowed unparenthesised in `if`/`while`/`for`/`match` heads.

## Sum types and match

```tallow
fn label(e: Entry) -> own str {
	return match e {
		File { name, size } if size > 1024 => "${name} (big)",
		File { name, .. }                  => name.dup(),
		Dir { name }                       => "${name}/",
	};
}
```
Patterns: `_`, `x`, literals (`1 -1 'c' "s" true`), `Variant`, `Variant { f, g = pat, .. }`, `Type.Variant {..}`, `some p`, `none`, `ok p`, `err e`, `.Member` (enum shorthand), `(p1, p2)` (tuples). Guards `pat if cond` (simple expressions). Exhaustive (E0501 lists missing cases); arms after `_` are E0502. Block arms `{ stmts; value }` (value = last expr without `;`) or diverge with `return`; `=> break`, `=> continue`, `=> return e` are allowed directly. `e is Dir` tests a tag; enums compare with `==` and cast with `as i64`.

Tuples (tallow 0.5): `fn f() -> (own str, i64)`, `return (a, n)`, `let (s, n) = f();` (`_` skips), `t.0`, `match (a, b) { (true, _) => .. }`. 0.14: `t.0 = v` on a `var` tuple; `[(i64, str)]` (GArray of structs, `xs[i]` borrowed view, push moves in, pop hands back); `{str: (i64, str)}` with `m[k]: ?(i64, str)` (borrowed pointer; `match m[k] { some t => t.0 }`); `for _ in 0..n`. Not: tuple struct fields, written `?(A, B)` types, nested tuples (E0209). C: value struct `TlwTupleN {f0, f1}`; pointer elements own by default; owning tuple locals clear at scope end. Not in arrays/maps/fields/optionals/nested, and no `t.0 = v` (E0209); left out of `--gir`.

## Clauses, guards, where (tallow 0.5)

```tallow
area :: Shape -> f64
area(Circle { r }) = 3.0 * r * r
area(Rect { w, h }) = s * s
	where s = w * h
classify :: i64 -> str
classify(n)
	| n < 0 = "negative"
	| otherwise = "non-negative"
```
Adjacent clauses → one fn whose body is a match on the params (tuple of them if >1); params named by clause 1 (`arg0` where it has a pattern). Failing guards fall through to the next clause. `where` binds before guards → those guards must end in `otherwise` (E0506). Missing cases E0501 (exact for variants/bool/optional columns). A top-level `|` inside a guard ends it — parenthesize bitwise or.

## Async (tallow 0.7, libdex)

`async fn f(a: str) -> own str { let v = await g(1); .. }`; calls return `future<T>` (a display name only; not writable in annotations); `await` only in async fns (E0804), rejections propagate; `fail`/`?` reject. Sync code: `block(f(x))?` or `match block(..) { ok/err }` (E0805 inside async). Futures carry (), bool, int, i64, u64, f64, own str, GObjects, boxed types (GIR records with a GType like `GLib.Bytes`, `@gtype(boxed)`; 0.13.4). Borrowed args copied (str/GObject/fn) else `own`. GIO `foo_async`+`foo_finish` → `x.foo_async(args)` future. C: `DexFuture *f(..)` + `f__fiber`; `tallow build` links libdex-1.

## Pure functions (tallow 0.5, 0.17)

`pure fn f(..)`, `pure f :: ..`, `pure extern fn`. Checked only (same C): calls only pure fns, no `inline`, no mutation of borrowed params (locals are fine) → else E0608. Prelude `str_*`, `bytes_slice`, all `buf_*` (changing ones `@changes(b)`: pure code may use a Buf it owns, 0.25.0) and all of `tallow.list` are pure.

0.17 (pure reach):
- `own` params may change (assign, fields, elements, push/pop/insert/remove/clear/sort, map remove): the caller moved them in. Since 0.25.0 the param itself is assignable too (`s = "${s}!";`); borrowed/scalar params stay E0407. `pure fn step(vm: own Vm) -> own Vm { vm.pc += 1; return vm; }` threads state with no copy.
- `pure fn(A) -> R` type: pure code may call it; same C (`TlwClosure *`). A pure named fn's value is `pure fn`; a lambda where `pure fn` is expected is checked pure, captures read-only (`var` capture `+=` → E0608). `pure fn` → `fn` coerces; `fn` → `pure fn` is E0612. Invariant inside `[..]`/maps/tuples. Generic instances for it mangle `pfn`.
- A pure fn may call its own plain `fn` params (effect polymorphism): from impure code pass anything; from pure code args for plain `fn` params of a pure callee must be pure (E0612): `pure fn` value, pure named fn, lambda (checked pure), or the caller's own `fn` param forwarded. So `L.map(xs, \x -> x * x)` works inside `pure fn`. Not callable: a plain `fn` in a local, field, optional or capture.
- 0.25.0 `@changes(b) pure fn f(b: T, ..)` / `@changes(b) pure extern fn` (0.25.1 also `@changes(b)` before `pure f :: T -> ..`): may change borrowed param `b` in place (same C); pure callers pass only what they may change (local, own param, under those, their own @changes param) else E0608; misuse (impure fn, own/scalar/GObject/unknown param) E0621; borrowck counts the call as changing `b`; as a value it is a plain `fn`. Prelude Buf fns use it.
- 0.25.0: a borrowed param stays read-only through anything pointing into it: match bindings, `for` vars, `let`/`var` of a borrowed place, values picked by `match`/`??`, borrowed call results (E0608 "... (through `p`, which points into it)"). Same for pure-lambda captures; contracts change no param (`own` too) nor `result`. Rebinding the local is fine. GObjects are shared: pure code changes only one it made with `let d = Cls { .. }`; via a param (even `own`) is E0608.

## Tail calls (tallow 0.15)

`return f(..)` inside `f` (also a clause/guard value) → jump to the top with params reassigned: constant stack. Borrowed pointer params must get a borrowed param / its field or element / a literal (locals are freed by the jump); scalars and `own` params take anything. Not in lambdas, async, fallible or dict fns; no mutual recursion. `@tailrec` before the fn → every self call must be such a tail call (E0421).

## Computed constants (tallow 0.15)

Top-level `let X = fib(50);` / `let N = 1 << 7;` / `let OK = A > B;`: integer/bool constants may call `pure` Tallow fns (loops, match, recursion; not `extern` C) and refer to other constants in any order; folded to a C literal (`G_GINT64_CONSTANT(...)`). Overflow, /0, out of type range, cycles, >10M steps, >10k nested calls, impure/extern calls → E0611.

## Contracts (tallow 0.15)

`fn f(n: i64) -> i64 requires n >= 0 ensures result >= n decreases n { .. }` (clauses between signature and body; after a `::` signature use the first clause's param names); `while c invariant e decreases m { .. }`. Conditions are pure (E0608); `ensures` sees `result`, not `own` params (E0610). Runtime: `tlw_contract_failed` abort, `-DTLW_CONTRACTS=0` drops checks; `ensures` → wrapper around static `f__body`. Contract evaluation does not re-check contracts (0.32.3, Eiffel rule): calls made while a clause runs skip their own clauses (`tlw_contract_begin`/`_end` depth guard; suet `chk_begin`/`chk_end`), so `ensures f(x) == result` terminates. `tallow verify FILE` (z3/cvc5, `TALLOW_SMT`): proves ensures/requires-at-calls/asserts/invariants/decreases/no div-by-zero/no overflow (`--no-overflow`) for int/bool functions; modular calls; small pure uncontracted calls are inlined (0.35.2; recursion/loops/>40 stmts/3 deep stay uninterpreted; callee assumed sound, result in range); `tallow.math` `wrap_u64`/`wrap_i64`/`wrapping_{add,sub,mul}_u64` (0.35.2) mark intended wraps: modular in verify, no overflow obligation; inside a callee's clause a contracted call is a plain pure function (0.35.2; `ensures f(result) == result` used to recurse until OOM); 0.35.3: a contracted pure fn that is loop-free, <=40 stmts and non-recursive is transparent: callers get `r == body(args)` (under its requires) besides its ensures, and a self-call in its own clause is unfolded once (`ensures clamp8(result) == result` proves); recursive fns (found while unfolding) stay opaque; loops cut by invariant; other functions "skipped". `-o DIR` keeps .smt2, `--timeout`, `--no-counterexample`. Not on async (E0209), no `ensures` on fallible. 0.34: `old(e)` in `ensures` = entry value (numbers/bool/enum/str only, E0625; only params/consts, E0626; ensures only, E0624; own params readable inside it), quantifiers in any clause: `forall i in a..b: p`, `exists x in xs: p`, `forall i, x in xs: p` (body extends right; contextual words, E0627); verify proves int-range quantifiers (SMT forall/exists), skips array ones. `tallow fuzz FILE` (0.31) tests the same contracts by generated inputs (ints/bool/f64/f32/str/arrays/optionals/root-module structs and sums incl. recursive and generic instances; other params skip the function): `requires` comparisons with constants (`n >= 0`, `s.len() <= 8`, named consts incl. `M.LIM`) bound the generation, others filter; 0.35.2: bounds between params (`i < xs.len()`) are dependent draws, `||` of ranges alternatives; 0.35.3: int-array element facts (`forall x in xs: 0 <= x && x <= 9`, `forall x in ls: x <= b.len()`, ascending `forall i in 1..xs.len(): xs[i - 1] < xs[i]`, pinned `xs[0] == 0`) guide generation (sorted/deduped/pinned after the draw), so a line table `ls` is drawn consistent; unit params (`i64<ms>`) and generic fns (instantiated `T = i64`/`str`/impls) are fuzzed; failures shrink to a Tallow call; `--seed` reproduces (with `--runs` when not 100: sizes grow over the run, 0.34). 0.34: `--max-int`/`--full-range`, `--ascii` (default UTF-8 text), `--backend=suet` with line coverage. Pure core: `import tallow.fuzz` (`Rng` value, `Dom`, `gen`, `shrink`, `show`). See [cli.md](cli.md).

## Generic sums (tallow 0.15)

`type Tree<a> = Leaf | Node { left: own Tree<a>, value: a, right: own Tree<a> };` used as `Tree<i64>` (`Result<t, e>`, nested `Box<Box<i64>>` ok). Each argument list is its own C sum (`Tree__i64`, `tree__i64_new_node`). Construction takes args from the expected type, else infers from field values; `Leaf`/`Err {..}` alone need an expected type (E0406). Generic fns: `size :: Tree<a> -> i64`. Wrong arg count E0406. Not over dict-constrained tvars (E0209, use @specialize); not in `--gir`.

## Math (tallow 0.15)

`a ** b`: tighter than `*` and prefix `-` (`-x ** 2` = `-(x ** 2)`), right-assoc, rhs may be negated; f64 → `pow`, ints → `tlw_pow_i64` (negative exp panics). Operators on structs/sums/externs via `import tallow.ops;` impls: Add Sub Mul Div Rem Pow(`exp: i64`) Neg (`-> own Self`), Eq (`eq -> bool`), Ord (`cmp -> i64`; `<` = `cmp(a,b) < 0`; `==` falls back to Ord). Static direct calls; missing impl E0405. `own Self` iface returns allowed; calling one through a dict is E0209. `import tallow.math as M`: libm (`sqrt sin ln ...`), `PI E I64_MAX`, `checked_add/sub/mul/div/pow -> ?i64`, `wrapping_*`, `saturating_*`, `mul_div(a,b,d)`/`mul_mod(a,b,d) -> ?i64` (0.35.4: product exact in 128 bits, truncating; none on d == 0 or overflow), `div_floor mod_floor gcd lcm isqrt is_prime factorial choose`. `import tallow.num as N` (GMP/MPFR): `N.big(5)`, `N.big_parse(s, 10)`, `N.big_factorial(n)`, `N.rational(1, 3)`, `N.big_float(2.0, 256)`, `N.big_pi(prec)`; operators work; `x.to_str()` (`BigFloat.to_str(digits)`). `uses pkg "name";` links a pkg-config package.

## Capabilities (tallow 0.18)

Opt-in: nothing checked or sandboxed until a module/fn outside std declares one (`uses none;` = empty set, checking on). Module: `uses fs.read("/etc"), fs("/tmp"), net.connect(443), exec, env;` (several lines add up; `lua` in the list = `uses lua`). Fn clause after the signature (beside `requires`): `fn f() -> own str ! GError uses exec { .. }`; must stay within the module's grant (E1003). Extern: `extern fn x(..) = "c_x" uses fs.read;` (trusted in `tallow.*`/prelude; a user `extern fn` also needs `ffi`). Names: `fs fs.read fs.write` (path arg), `net net.connect net.bind` (port arg), `exec` (path arg), `env ffi gui none`; unknown E1001, wrong arg E1004. Static check per kind, transitive: a fn needs its own effects (`$(...)`/pipelines/`.proc()`/`inline bash`/`run_command` → exec; `read_file file_exists dir_exists glob""` `<` → fs.read; `write_file mkdir_p` `>`/`>>` → fs.write; `getenv` → env; `inline c`/`inline lua`/user extern → ffi; GIR by table: GLib none except getenv/spawn/file fns, Gio fs except path-only GFile/list/action/stream bits, sockets/resolver/dbus → net, subprocess → exec, Gtk/Gdk/Adw/Pango → gui, Soup → net, unknown namespace → ffi) plus its callees'; missing → E1002 with call-chain notes. Fn values/lambdas charged where made; iface calls charge every impl. Tests unchecked. Paths/ports enforced at run time: `main` gets `static const gchar *const tlw_caps[] = {"fs:/tmp", ..., NULL};` + `tlw_caps_apply(tlw_caps);` first (Landlock fs + TCP ports from ABI 4, seccomp: no execve without exec, no AF_INET/AF_INET6/AF_PACKET sockets without net, no io_uring). Baseline: read /usr /lib* /proc/self ld.so.cache localtime, rw /dev/null; stdio fds kept. No Landlock → warning, runs. `TLW_CAPS_DEBUG=1` prints rules. `tallow check --caps f.tlw` → YAML needs per fn. Docs: docs/language/capabilities.org.

Deferred sandbox (0.24): `uses fs("/tmp"), sandbox(deferred);` (main's module or main's clause only, E1006; only mode `deferred`, E1004; grants nothing, not in `tlw_caps`). Prologue becomes `tlw_caps_defer(tlw_caps);`; main decides after reading config: `sandbox_apply() -> bool` (= `tlw_caps_sandbox_apply`, applies the recorded set, true when whole; idempotent; refused after decline; honours `tlw_caps_inhibit`), `sandbox_decline(reason)` (stderr `tallow: sandbox: declined (REASON); running without the sandbox` unless `TLW_CAPS_QUIET=1`; final), `sandbox_active() -> bool` (= `tlw_caps_active`). 0.37: `sandbox_apply_within(caps: [str]) -> bool` (= `tlw_caps_sandbox_apply_within`) applies only `caps` (strings like the prologue's: `"fs:~/.config/app"`, `"fs.write:/var/log/app"`, `"net"`, `"net.connect:443"`, `"exec:/usr/bin"`), each of which must be covered by the declared set (`tlw_caps_covers`: path under a declared path of the same/wider kind after `~`/relative/`..` resolution; `net` ⊇ `net.connect`/`net.bind`; portless ⊇ ported; `exec` ⊇ `exec:DIR`); an uncovered entry is left out with `tallow: sandbox: X is not in the declared set; left out` and the result is false (narrows, never widens); idempotent with `sandbox_apply()`, counts for E1005. Static check (E1002) unchanged: code before the call is still held to the set. E1005: every path of main reaching its end or a `return` must call one of them directly in main's body (both `if` branches / every `match` arm; loop bodies, lambdas, helpers, rhs of `&& || ??` don't count); early exits exempt = `return` of a constant/nothing nested in if/match/loop, `?`. `--caps` YAML: `sandbox: deferred`. suet: `tallow-suet run` records (`suet_caps_defer`), driver enforces `Policy.prog` from the `sandbox_apply()` call on, never after a decline.

## Interfaces (tallow 0.6)

```tallow
iface Describe { fn describe(self) -> own str; }
impl Describe for Entry { fn describe(self) -> own str = match self { .. }; }   /* also entry_describe */
describe_all :: Describe a => [a] -> own [str]      /* or fn f<T: Describe>(xs: [T]) */
@specialize                                          /* per-type copies instead of a vtable */
```
Dictionary passing: one C fn with `const DescribeVtable *tlw_dict_a`; `x.describe()` → `tlw_dict_a->describe(x)`; caller passes `&entry_describe_vtable`. Constrained values are borrowed; all type vars must be constrained (else @specialize). E0310 no impl, E0311 impl mismatch (a mistyped lowercase param type is a type var, so it shows as E0311). Methods only via `x.m()`.

## Generics (tallow 0.5)

`map :: [a] -> (fn(a) -> b) -> own [b]` (lowercase non-type names are type variables) or `fn first<T>(xs: [T], d: T) -> T`. Bound per call from arguments (lambdas last); E0406 if not inferable. One C function per binding: `map__i64__str`. Errors in an instance point at the generic's lines. `std`: extras live under `tallow.extras.*` (0.36.0): `tallow.extras.tui.{term,screen,text,input}` for terminal UIs (raw mode, frames with diffs, display width, key decoding; see docs/reference/stdlib.org#extras). `import tallow.list as L;` — map, map_indexed, filter, fold, each, any, all, count, find, index_of, take, drop, reverse, range, sum (selection results are `[borrow a]`).

## Optionals

`x ?? default`, `match x { some v => .., none => .. }`, `x.expect("why")` (0.40; panics with the reason; `.unwrap()` warns W1701 outside tests), `x.is_some()`, `x == none`. `?T == ?T` / `!=` (0.32.3, T scalar/enum/str): both none, or both some and equal; `?T == T` means `== some(v)` (scalar side wrapped in check; `str` not wrapped, same pointer); `<` on optionals stays E0405 (hint: unwrap first). 0.34: also `?P == ?P` / `?P != P` for struct/sum/extern P with `impl Eq` or `impl Ord` (tallow.ops): C `((a == NULL || b == NULL) ? (a == b) : p_eq(a, b))`, suet tmp slots + is_none + call; without an impl E0405 names the needed impl. C: `(!(a).has == !(b).has && (!(a).has || (a).val == (b).val))`, `?str` → `tlw_str_eq` (NULL-safe); suet `copt_eq` (two tmp slots, is_none both, then compare). Maps index to optionals: `m[k] ?? 0`.

## Functions and methods

`x.m(a)` → `typename_m(x, a)` looked up in the type's module, current scope, prelude (`s.trim()` → `str_trim(s)`). Builtins: `panic(msg)`, `exit(code)`, `assert(cond)`, `fail(msg|err)`, `take(place)` / `replace(place, v)` (0.25.0, ownership.md).
A function in a struct field (0.25.2): `(s.f)(x)` calls the field's `fn` value; `s.f(x)` calls it when there is no method `s_f` (a method of the same name wins; parentheses pick the field). C: `((R (*)(gpointer, A))((s)->f)->fn)(((s)->f)->env, x)`.
Borrowed results: `fn get(m: Map, key: str) -> borrow(m) str` names the params the result points into when elision cannot tell (0.17, E0618); `name :: Map -> str -> borrow(m) str` too. `unsafe fn` / `pure unsafe fn` and `unsafe { }` (0.17) switch off borrow errors and change no C; calls of an `unsafe fn` need `unsafe { }` (E0620). See ownership.md.
`main`: `fn main()`, `fn main(args: [str]) -> int`, optional `! GError` (failure prints `prog: error: msg`, exit 1).

## Strings

`len bytes starts_with ends_with contains find rfind find_byte rfind_byte parse_i64 parse_f64 parse_u64_radix trim trim_start upper lower replace repeat strip_prefix strip_suffix split lines basename dirname path_join c_escape dedent cmp dup`; `s[i]` → `u8` (O(i): no stored length; loop with `for i, c in s` or `s.bytes()[i]`, not `while i < s.len()`); `s[i..j]`, `s[i..]` → owned copies. `Buf`: `buf_new() push push_byte push_i64 push_indent len str take clear truncate`.

## Collections

Arrays: `len is_empty push pop last remove clear`, `insert` (pointer elements only), `sort`/`join` on `[str]`; `xs[i]` bounds-checked; `[]` needs a known type. Maps: `m[k]` (optional), `m[k] = v`, `has remove len keys` (sorted). `[borrow str]` holds borrowed strings; it may go to a `pure` generic fn's borrowed `[a]` (`L.reverse(xs) |> L.take(2)`, 0.13.4), not to impure ones (E0401).

## Prelude I/O

`print printerr write write_err read_file write_file read_stdin file_exists dir_exists mkdir_p getenv run_command`; bytes: `s.bytes()` (`own [u8]`, O(1) indexing) and `bytes_slice(b, i, j)`.

## Reload state (0.29)

```tallow
@state
struct State { total: i64, note: own str }   /* one per program (E1401, E1402) */
fn state_init() -> own State { return State { total = 0, note = "" }; }   /* required (E1403) */
struct StateV1 { count: i64 }                   /* the running build's layout, any name */
@migrate
pure fn migrate(old: own StateV1) -> own State { return State { total = old.count, note = "" }; }
```
Accessors are impure (pure code cannot call them). Migrations: `pure` (E1404), `(old: own PlainStruct) -> own State [! GError]` (E1405), need `@state` (E1406), one per input layout (E1407), not the current layout (E1408), `@migrate` before a fn (E1409). Matched by structural layout (field names/types/ownership; own struct/sum names ignored). Reload: same layout → kept; changed + migration → trial in a forked child, then for real (`::state-migrated`); no migration → refused, message quotes the running decl; trial fails/panics/crashes → refused at the swap, old code + state kept. Old-build closures reading a migrated state panic (layout check in get). suet: unsupported. Docs: docs/language/reload-state.org.

## Units of measure (tallow 0.30)

`unit m;`, `f64<m/s>`, `5.0<m>`: checked at compile time, erased in C. See [units.md](units.md).
