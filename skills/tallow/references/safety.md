# Safety features (tallow 0.39)

The rule: the safe form is the short one; the risky form has a name you can grep for.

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
