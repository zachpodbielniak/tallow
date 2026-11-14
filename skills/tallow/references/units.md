# Units of measure (tallow 0.30)

Source of truth: `docs/language/units.org`.

```tallow
import tallow.units;                     /* SI: m kg s A K mol cd, Hz N Pa J W C V ohm */
unit knots;                              /* a base unit; `unit N = kg*m/s^2;` an alias (same type) */
let v = 100.0<m> / 9.58<s>;              /* f64<m/s>; `<` touches the type/number; `v > 10.0` is E1101, write 10.0<m/s> */
pure fn to_mps(v: f64<knots>) -> f64<m/s> = ((v as f64) * 0.514444) as f64<m/s>;   /* conversions are functions */
```
`*` `/` combine units; `+ - %`, comparisons, `+=` need equal units (E1101); slots need the exact unit (E1102); `x ** n` with an integer literal `n` raises the unit (0.35: `d ** 2` is `m^2`), any other `**` and bitwise need dimensionless (E1107); `x *= k` needs plain `k` (E1108). `as` adds a unit to a plain number or strips one, never relabels (E1106). `as` binds tighter than `*` `/` (postfix on one operand): `a / b as i64<ms>` is `a / (b as i64<ms>)` → `1/ms`; write `(a / b) as i64<ms>`; E1102 hints this when the slot's found unit is the reciprocal or the right operand of `*`/`/` is an unparenthesized unit cast (0.32.3). C/GIR plain-number params need an explicit strip `x as f64` (E1105). Units on numbers only (E1104); exponents stay within ±1000000, written or reached by powers, aliases or `*` `/` (E1501, 0.35.1); `${v}` prints the number. Patterns may carry the unit: `3<s> =>` (0.35; another unit E1101; plain `3 =>` still matches). Same-spelled different units (two modules' `m`) are shown qualified in diagnostics (`lib.a.m`). `--gir`: units go in `<attribute name="tallow.unit" value="m/s"/>` (0.35). Erased in C (`gdouble`). docs/language/units.org.

Scaled units (0.35): `unit km = 1000 * m;`, `unit ms = 0.001 * s;`, `unit knot = 1852.0/3600.0 * m/s;` (factor = literals joined by `*` `/`, then `*` unit; exact integer ratio; E1116 if not positive / overflows). A scaled unit is its own type; convert explicitly with `x.to<km>()`, `v.to<m/s>()` (`<` touches `to`, `()` follows): same dimension after expanding scaled units, else E1114; integers only by whole factors (`3<km>.to<m>()` ok, `1500<m>.to<km>()` E1115: go through `f64`). C: `(d / 1000.0)`, `((v * 5.0) / 18.0)`. No offset units (Celsius).

Unit variables (0.35): `pure fn sq<u>(x: f64<u>) -> f64<u^2>`, `fn clamp<unit u>(v: f64<u>, lo: f64<u>, hi: f64<u>) -> f64<u>`, `fn ratio<a, b>(x: f64<a>, y: f64<b>) -> f64<a/b>`. A `<...>` name is a unit variable when written `unit u` or used only inside units (both ways: E1111). Rigid in the body (`x * x` is `u^2`, `0.0<u>` works); solved per call from the arguments' units by integer linear algebra (`tallowc.units` `unit_unify`); a contradicting argument is E1102 against the others (`clamp(x, 0.0, 1.0)` with `x: f64<m>`: write `0.0<m>`); undecided (only in the result, only in `a*b`) E1112; fractional exponent (`u^2` vs `m^3`) E1113. Compiled once (no instance per unit); `<T, unit u>` makes instances per `T` only. Constrained (`T: I`) + unit vars need `@specialize`.

