# Safety features (tallow 0.40)

The rule: the safe form is the short one; the risky form has a name you can grep for. Overview, the table of names and the known gaps: `docs/language/safety.org`.

## Newtypes

Source of truth: `docs/language/newtypes.org`.

```tallow
newtype AccountId = i64;                 /* base: number (with unit), bool, str, array, map, struct, sum, extern type, newtype */
newtype Email = str;                     /* E1601: optional, tuple, fn, future, (); E1602: cycle */
let a = AccountId(7);                    /* in: the only way, even for a literal */
let n: i64 = a.raw();                    /* out; `as` is E0414 */
pure fn email_domain(e: Email) -> own str { .. }   /* methods: e.domain() */
let ROOT: AccountId = AccountId(1);      /* constants work; M.Email(x) through a module */
```
Ownership passes through both ways (`Email(owned)` is owned and takes the string). Allowed on a newtype: `==`/`!=` (number, bool, str, enum base), `<` etc. (number, str base), `"${a}"`, `.dup()` (str base), map key, optionals, arrays, generics (an instance per newtype). Everything else needs `.raw()`: arithmetic, fields, indexing, `for`, literal patterns, base methods. Erased in C and suet: an `Email` is a `gchar *`. `tallow fuzz` and `prop` parameters cannot be newtypes: take the base and construct in the body.

## `@private`: types only their module makes

```tallow
module app.percent;
@private newtype Percent = i64;          /* also @private struct / @private type */
pure fn percent_parse(n: i64) -> ?Percent { if n < 0 || n > 100 { return none; } return Percent(n); }
```
In another module `Percent(250)`, `Account { .. }`, a private sum's variant, `a.field = v`, `a.tags.push(..)`, `take(a.name)` are E1603, and so are `let t = a.tags; t.push(..)` and a function that changes `a.tags` when given it (0.48); `.raw()`, fields, `match` and passing values around are fine. A `@private newtype` needs an immutable base (number, bool, str, enum): array/map/struct/sum/extern is E1601 (use a `@private struct`). `@private fn` is E1604 (`@internal` is for functions). Aliased containers (`let t = a.tags; t.push(..)`) are not caught. Pattern: one parse function per checked type.

## `@secret`: values that do not leak

```tallow
@secret newtype ApiKey = str;            /* base str or [u8] only (E1601) */
let k = ApiKey(line);                    /* move the string in: a .dup()'s original is not wiped */
send("Bearer ${k.expose()}");            /* the only way out; borrows; not on a temporary */
```
E1605: `"${k}"` (generics too), `k == j`, `{ApiKey: V}`, `k.raw()`. Wiped with `explicit_bzero` before every free (`tlw_secret_free`); on suet checked but not wiped. Combines with `@private`. `grep -n 'expose()'` is the audit.

## `.expect("why")` and warnings

`x.expect("checked by read() above")` takes the value of a `?T`; on `none` it panics with the reason. The reason is a non-empty plain literal (E0422). `.unwrap()` outside `test`/`prop` blocks is the warning W1701. A `W` code never changes the exit status (`tallow: 1 warning` on stderr); `test-check.c`'s `expect_warnings()` tests them. Prefer `??`, `match`, `x ?? fail("..")` where `none` can really happen.

## Integer overflow

Signed `+ - * **` and unary `-` panic when the result does not fit (`tallow: panic: integer overflow: A + B (f.tlw:3)`) in `build`, `run`, `test`, `fuzz`, libtallow loads (`overflow-checks` property) and suet. `--overflow=wrap`: two's complement (`-fwrapv`). `tallow render`/`tallowc` write the plain C operators unless `--overflow=trap`. Unsigned types are modulo 2^n. Meant to wrap: `M.wrapping_add` / `_sub` / `_mul`; may fail: `M.checked_add(a, b) ?? ..`. C: `tlw_trap_add_i64(a, b, "f.tlw:3")`, `tlw_trap_add_to_i64(&x, e, ..)` in `tlw-math.h`; suet ops `tadd tsub tmul tpow tneg tdiv`. (0.48) `/` and `%` by zero panic too (unsigned and `--overflow=wrap` included; C: `tlw_trap_div`, `tlw_trap_mod`, `tlw_trap_nonzero`). A cast keeps the low bits; an integer literal out of its type's range, or a cast of one that loses bits (`300 as u8`), is E0401; `-1 as u32` is fine.

## Strict mode and the unsafe report

`strict: true` in `tallow.yaml`, or `--strict`: every `W` code is an error, `--overflow=wrap` is refused, and each `@critical` function's contract must be proved by z3/cvc5 (E1704, with the failed obligations as notes; no solver is an error too). `@critical` needs `requires`/`ensures` on a non-generic, non-async function (E1703).

`tallow check --unsafe-report [FILE]` prints YAML: `total`, `counts` per kind (`inline c/lua/bash`, `extern fn`, `unsafe`, `wrapping`, `unwrap`, `expect`, `expose`), `places` with `file`, `line`, `kind`, `what`. Own modules only. New warning: `diag_warn()` + `W17xx` in `diag.tlw`, docs, an `expect_warnings()` test; new named risk: `note_risk()` + `risk_kinds()`.

## `@point`: positions

`@point newtype Seat = i64;` (number base, else E1607): `Seat - Seat` is `i64`, `Seat ± i64` and `i64 + Seat` are `Seat`, `+=`/`-=` take `i64`; `Seat + Seat`, `* 2`, unary `-` are E0405. Combines with units (`Timestamp = i64<us>`).

## The sandbox on macOS

A program that declares capabilities is checked by the compiler as everywhere, but at run time nothing confines it: `tlw_caps_apply()` prints one `tallow: sandbox: ...` warning on stderr and returns false, `tlw_caps_active()` stays false, and the program runs on. Suet's own checks (`tallow-suet --sandbox`, `TallowSuet:sandbox`) do not need the kernel and work as on Linux. Tests that need the kernel's part say `@needs landlock` and are skipped.
