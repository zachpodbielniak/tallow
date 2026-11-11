# Ownership

Every pointer slot owns or borrows.

| Slot | Default |
|------|---------|
| parameter | borrow (`own T` to take ownership) |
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
| borrowed value into an owning slot | E0601 → `.dup()` it, or make the source own |
| return a temporary / an own local from a borrow-returning fn | E0602 → declare `-> own T` |
| a borrowing var/field given a temporary | E0603 → make the slot `own` |
| `let x = match call()? { some v => v, .. }` (a binding of a temporary scrutinee) | E0603 → `let r = call()?;` then `match r` |
| `let v = f(["a"])` / `let x = s.split(",")[0]` (borrowed result of a temporary argument or collection, 0.14) | E0603 → bind the argument / collection first |
| fresh value passed to a borrowing param | fine: held in a statement-scoped `g_autofree`/`g_autoptr` temporary |
| owned value as a statement (`f();`) | freed immediately |
| reassigning an own var | old value freed after the new one is computed |
| use after a move on any path (tallow 0.4) | E0604 → move `x.dup()`/`obj.ref()`, reassign, or return/break after the move |
| outer local moved inside a loop | E0604 at the move (next iteration sees it empty) |
| `move` of a borrow / field / scalar | E0605 |

## Moves (tallow 0.4)

```tallow
let n = consume(move s);    /* explicit: g_steal_pointer(&s); s empty after */
xs.push(t);                 /* implicit move of an own local */
s = "again";                /* reassignment refills s */
let g = f.ref();            /* GObject copy: g_object_ref */
```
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
