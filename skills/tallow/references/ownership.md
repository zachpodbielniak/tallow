# Ownership

Every pointer slot owns or borrows.

| Slot | Default |
|------|---------|
| parameter | borrow (`own T` to take ownership; an `own` param is assignable like a `var`, 0.25.0) |
| result | borrow (`-> own T` to return a fresh value) |
| struct / variant field | own (`borrow T` to hold a reference) |
| array element / map value | own (`[borrow T]`) |
| `let x = e` | own when `e` is fresh (call returning own, interpolation, constructor, literal array/map, moved own local) or `none`, else borrow |

## Expression modes

- **owned**: fresh value, no home yet (interpolation, `own` call, constructor, `.dup()`, slice).
- **own local**: an owning binding; moves when passed to an owning slot (`g_steal_pointer`).
- **borrowed**: param, field, element, `last()`.
- **literal**: `"text"` — borrowed, `g_strdup`'d automatically when an owned str is required.

## Rules and errors

| Situation | Result |
|-----------|--------|
| borrowed value into an owning slot | E0601 → `.dup()` a `str` (`.ref()` a GObject); structs, sums, arrays, maps have no `.dup()`: move an owned one in or rebuild from copies |
| return a temporary / an own local from a borrow-returning fn | E0602 → declare `-> own T` |
| a borrowing var/field given a temporary | E0603 → make the slot `own` |
| `let x = match call()? { some v => v, .. }` (a binding of a temporary scrutinee) | E0603 → `let r = call()?;` then `match r` |
| `let v = f(["a"])` / `let x = s.split(",")[0]` (borrowed result of a temporary argument or collection, 0.14) | E0603 → bind the argument / collection first |
| fresh value passed to a borrowing param | fine: held in a statement-scoped `g_autofree`/`g_autoptr` temporary |
| owned value as a statement (`f();`) | freed immediately |
| reassigning an own var | old value freed after the new one is computed |
| use after a move on any path (tallow 0.4) | E0604 → move `x.dup()`/`obj.ref()`, reassign, or return/break after the move |
| outer local moved inside a loop | E0604 at the move (next iteration sees it empty) |
| `move` of a borrow / field / scalar | E0605 → a field: `take(x.f)` / `replace(x.f, v)` (0.25.0) |

## Moves (tallow 0.4)

```tallow
let n = consume(move s);    /* explicit: g_steal_pointer(&s); s empty after */
xs.push(t);                 /* implicit move of an own local */
s = "again";                /* reassignment refills s */
let g = f.ref();            /* GObject copy: g_object_ref */
```
Taking out of a place (0.25.0): `replace(p, v)` stores `v` in `p` and returns the old value (owned); `take(p)` leaves the empty value (`none`, `""`, `[]`, `{}`; other types E0623 → use `replace`; structs deliberately get no "all fields empty" value (0.25.1 decision): use `replace(p, idle())` with a named placeholder fn, or a `?T` slot + `take`). `p` = owning `var` local / `own` param / owning struct field (also plain `@gtype` fields) / owning element of a `var` tuple / owning array element; else E0622 (scalar, borrowing slot, `let` local, map lookup, GObject property). It is a write: earlier borrows of `p` die (E0613); pure code takes only from what it may change (E0608). State threading: `app.ui = update(take_or_replace(app.ui), ev);`. An owning tuple local moves whole: `let (a, b) = move t;` (a `match` on a tuple binds by borrow).

Branches join conservatively (moved on any live path = moved); diverging paths (`return`, `break`, `continue`, diverging arms) are dropped.

## C shape

`own str` → `g_autofree gchar *`, `borrow str` → `const gchar *`, own struct → `g_autoptr(T)`, extern → cleanup attribute. Moves are `g_steal_pointer(&x)`. GIR: own = `(transfer full)`, borrow = `(transfer none)`.

## Patterns

```tallow
struct User { name: own str }
fn make(n: str) -> own User { return User { name = n.dup() }; }
fn rename(u: User, n: str) { u.name = n.dup(); }          /* old name freed */
fn take(u: own User) -> i64 { return u.name.len(); }    /* u freed on return */
```

## Borrow checker (tallow 0.17)

Every borrow is followed to its owner (through fields, elements, match bindings, loop variables, `[borrow T]` slots and borrowed call results) and must not be used after its owner may have freed it. Liveness is per path (non-lexical): a borrow not used again is no obstacle.

| Situation | Code | Fix |
|-----------|------|-----|
| assign / `remove` / `pop` / `clear` the place a live borrow points at (or above it); a call whose summary may do that | E0613 | use the borrow first, `.dup()` it, or change after the last use |
| `push` / `insert` / `sort` an array of **tuples** (inline storage) while an element is borrowed | E0613 | same |
| (0.42) an operand frees what an earlier operand of the same expression borrows (`"${u.name} ${rename(u)}"`, `[u.name, rename(u)]`, `f(u.name, rename(u))`; the other way round, `f(rename(u), u.name)`, is fine since 0.48); a guard frees what the scrutinee borrows | E0613 | bind the later operand's result first |
| (0.43) a method argument frees, moves or replaces what the receiver points into (`top(b).push(popped(b))`); reads and other changes are fine, and so is a callee that pops only what it pushed | E0613 | compute the argument in a `let` first |
| (0.48) the target of an assignment frees its value or container (`xs[clear(b)] = b.name`, `b.nest[clear(b)][0] = 1`) | E0613 | compute the index in a `let` first |
| (0.42) a borrow of a temporary used after its statement / arm / loop | E0603 | name the temporary with `let` |
| move (`move x`, into an `own` slot) while borrowed | E0614 | use or copy first |
| owner freed at block / iteration end (incl. `break` / `continue`) while borrowed; a borrow of a local stored into a parameter's `borrow` slot | E0615 | declare the owner outside, or store an owned copy |
| change a collection a `for` loop walks (incl. `for k in m.keys()`) | E0616 | collect changes and apply after the loop, or walk by index |
| one call gets a value to change and a borrow of it (`reset(d.lines, d.lines[0])`) | E0617 | pass a copy |
| borrowed result, several candidate params | E0618 | `-> borrow(a, b) T` |
| returns a borrow of a param the signature does not list | E0619 | add it to `borrow(...)` |
| calls / takes an `unsafe fn` outside `unsafe { }` / `unsafe fn` | E0620 | wrap in `unsafe { }` |

- (0.48) Order: operands left to right (receiver first, constructor fields as written), an assigned value before its target (`xs[i()] = v()` runs `v` first; `n += f()` runs `f` before reading `n`), same on native / gccjit / suet. The C gets a `tlw_oN` variable where the order shows; mark helpers `pure` to keep the C plain.
- Not a write (never ends a borrow): scalar stores (`it.count = 3`), `push` / `insert` / `sort` on arrays of pointers (`[str]`, `[Item]`) and any map insert, which do not move existing elements (iterations still conflict).
- Elision: one candidate → that one; a method (`impl` / first param `self`) → the receiver; else write `-> borrow(a, b) T` (`-> borrow(a, b) own T` for an owned result holding borrows; also on `name :: A -> B -> borrow(x) R`). Candidates: borrowed Tallow-owned params whose type can hold what the result points at (its type, or for an owned result the types of its `borrow` slots), and (0.22) `own` params holding borrows of such types — e.g. `pure fn cargs(b_in: own Bc, e: Expr) -> own Bc` with `Bc.c: borrow Compiler` elides to `b_in`.
- (0.22) An owned argument holding borrows hands them to the call's result: after `let a = step(Acc { c = c })`, `a` still borrows `c`.
- Calls use the callee's summary (computed from its body, to a fixpoint): what it frees under each borrowed param, where its result points (`item_of(c, id)` → `c.modules[..].items[..]`), which params must not alias. `pure` callees change nothing; `extern` / closure / interface calls may change anything under a non-`str` borrowed arg unless `pure`.
- One writer or many readers applies to Tallow-owned values only. GObjects, GIR values, `GError`, futures: shared, untracked, never need `unsafe`.
- (0.42) Values holding borrows are followed however deep (struct in struct, sum payloads) and out of `pop` / `take` / `replace`.
- (0.47) What is read from a field of a `@gtype` object (class or boxed refcounted) is a borrow too. It ends (E0613) when that field of ANY object of the class may be freed: an assignment through any reference, a call that may do it, or a step that runs unnamed code (signal `emit`, property set, closure / interface / GIR / extern call, `await`, main loop, inline C with a call, last reference to something with a finalize hook) if some handler, lambda, function value, `async fn`, hook or, without `main`, exported function or writable `@prop` can free it. The note names that function. Fix: `o.name.dup()` / `o.kid.ref()` at the read (in a `let` of its own if an operand beside it changes things), or read after the change. To keep a struct alive across a callback: `@gtype(boxed, refcounted)` + `.ref()`.
- (0.48) `transfer none` results of GIR getters are borrows of the object: `let t = label.get_text(); label.set_text("x"); print(t)` is E0613; write `label.get_text().dup()` (`.ref()` for an object). Calls named `get_` / `is_` / `has_` / `lookup` / `to_` .. and constructors without object arguments end nothing; any other call ends every text, and objects got from a related class. Static, interned and immutable (`GLib.Variant`, `Gio.File`, ..) results stay. Tables: `src/compiler/tallowc/girfx.tlw`.
- (0.48) A call holds a reference to an object, closure or counted record that code it runs may free (`a.set_enabled(false)` where a notify handler drops `a`): nothing to write. A `str` / array / plain struct there is E0613 "which it is given and still uses": `.dup()`.
- (0.48) A borrow inside a tuple, struct or array argument is followed into the callee, literals too: `chg(V { p = p })` ends borrows of `p.name`; `two(Two { p = p, s = p.name })` is E0617 ("another part of the same argument"). An overlap handed through a wrapper is found at the wrapper's caller. In `unsafe` it is vouched for and not asked of callers. `inline c` that assigns `o->field` counts as an assignment. `fn f(o: T) -> borrow(o) str = inline c (o) -> str {..}` makes the result a borrow of `o`; without `borrow(o)` it is not followed.
- Not covered: C compiled elsewhere that writes struct fields, other threads, `unsafe`.
- (0.46) A function value read from a place is a borrow of it (`let k = b.run; b.run = g; k(1)` is E0613; `apply(b.run, b)` E0617 when apply may assign it). Fix: `b.run.ref()` (owned), or use it before the change. `b.next(b)` where the closure replaces `b.next` is fine: the call holds a reference.
- (0.42) `var p = xs[0]` on a `[(i64, str)]` is a view: `p.1 = v` is E0601, `take(p.1)` E0622. A move in a `while` condition counts as in the loop (E0604). `&&`, `||`, `??`, `match`, blocks are ordered: `s.len() > 0 && eat(move s)` is fine.
- Closures hold no borrows (captures copy/move; a value holding borrows cannot be captured, E0603, 0.42); `move` capture of a borrowed value is E0614.
- `unsafe { }` / `unsafe fn`: no borrow error for operations inside; same C; summaries still include their changes. `inline c` / `lua` / `bash` are implicitly unsafe; `inline c` may change anything under a bound non-`str` pointer (in the summary), a borrowed inline result is untracked.
- `tallow explain E0613` prints the long explanation. `TLW_BC_STATS=1` prints the checker's work.

```tallow
let n = u.name;
u.name = "other";       /* E0613 */
print(n);

fn longer(a: str, b: str) -> borrow(a, b) str { ... }
unsafe { grow_while_walking(xs); }
```

