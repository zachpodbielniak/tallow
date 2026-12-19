# Value modules of the standard library (tallow 0.39)

Full tables: `docs/reference/stdlib.org`. All pure unless marked *effect*. Parse functions are the only way in, fail with a `@gerror` type that has one code per fault, and take `?`, `match .. { ok v => .., err e => .. }` and `e.matches(UuidError.Length)`.

## tallow.uuid (RFC 9562)

`uuid` is a built-in scalar: 16 bytes by value, `==`/`<` by bytes, `"${id}"` prints the 36 characters. No literal, no arithmetic, no `as`, no map key.

```tallow
import tallow.uuid;
let id = uuid_v7();                      /* effect; ascending per process; also uuid_v4, _v6, _v1 */
let u = uuid_parse(text)?;               /* UuidError.Length / Hyphen / Digit */
u.version(); u.variant(); u.bytes(); uuid_from_bytes(b) /* ?uuid */; uuid_v5(uuid_ns_dns(), "example.org");
```
C: `TlwUuid` (`unsigned __int128`) in `tlw-types.h`, functions in `tlw-uuid.{h,c}`. suet holds the text; an extern fn with a `uuid` in its signature calls `NAME_s` there.
