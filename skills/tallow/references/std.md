# Value modules of the standard library (tallow 0.39)

Full tables: `docs/reference/stdlib.org`. All pure unless marked *effect*. Parse functions are the only way in, fail with a `@gerror` type that has one code per fault, and take `?`, `match .. { ok v => .., err e => .. }` and `e.matches(UuidError.Length)`.

## tallow.uuid (RFC 9562)

`uuid` is a built-in scalar: 16 bytes by value, `==`/`<` by bytes, `"${id}"` prints the 36 characters. No literal, no arithmetic, no `as`, no map key.

```tallow
import tallow.uuid;
let id = uuid_v7();                      /* effect; ascending per process; also uuid_v4, _v6, _v1 */
let u = uuid_parse(text)?;               /* UuidError.Length / Hyphen / Digit */
u.version(); u.variant(); u.bytes(); uuid_from_bytes(b) /* ?uuid */; uuid_v5(uuid_ns_dns(), "example.org"); u.time() /* ?Timestamp */;
```
C: `TlwUuid` (`unsigned __int128`) in `tlw-types.h`, functions in `tlw-uuid.{h,c}`. suet holds the text; an extern fn with a `uuid` in its signature calls `NAME_s` there.

## tallow.time (RFC 3339)

```tallow
import tallow.time;                      /* units ns us ms minute hour day on tallow.units' s */
let t = timestamp_parse("1996-12-19T16:39:57-08:00")?;   /* TimeError.Syntax / Range / NoOffset / Precision */
let due = t + 90<minute>.to<us>();       /* Timestamp: @point newtype of i64<us>; duration = i64<us> */
let left: i64<us> = due - t;             /* t + t, t * 2 are E0405 */
due.to_str(); due.to_str_at(60<minute>); due.utc().year; t.unix() /* i64<s> */; timestamp_now() /* effect */;
```
Integers convert only to a finer unit. No time zones, no leap seconds. `to_str` requires years 0000–9999, which every parsed value has.

## tallow.encoding (RFC 4648)

`import tallow.encoding as Enc;` `Enc.base64_encode([u8]) -> own str`, `Enc.base64_decode(str)? -> own [u8]`; also `base64url_` (no padding), `base32_`, `base32hex_`, `hex_` (writes lower, reads either). `Enc.text_from_bytes(b)?` checks UTF-8 and refuses a zero byte. Strict: `EncodingError.Character` (whitespace too) / `Padding` / `Length` / `TrailingBits` / `NotText`. String to bytes: `s.bytes()`.

## tallow.crypto (FIPS 180-4, RFC 2104)

`sha256([u8]) -> own [u8]`, `hmac_sha256(key, msg) -> own [u8]`, `hmac_sha256_ok(key, msg, mac) -> bool` (use this to check a signature), `constant_time_eq(a, b) -> bool`. Digests are 32 bytes: `Enc.hex_encode(sha256(s.bytes()))`. Written in Tallow without data-dependent branches; the compare is `tlw_constant_time_eq` in C. No password hashing, encryption or public keys.

## tallow.json (RFC 8259)

```tallow
import tallow.json;
let doc = json_parse(text)?;             /* JsonError.Syntax / End / Trailing / BadNumber / BadString / DuplicateKey / Depth; message has line, column, offset */
let id = (doc.get("id") ?? json_null()).as_i64() ?? fail("no id");
for i in 0..doc.len() { .. doc.at(i) .. }                /* ?Json */
match doc { Object { keys, vals } => .., Int { n } => .., Number { text } => .., _ => .. }
var o = json_object(); o.set("say", json_text(s)); print(o.to_str());   /* to_lines(): pretty */
```
All pure. `Json` is `@private`: match freely, make with `json_null/bool/int/text/array/object/number/float`. Integers within i64 are `Int`; any other number keeps its text; `as_f64()` is the only way to a float. Nesting limit 512.

## tallow.uri (RFC 3986)

```tallow
import tallow.uri;
let base = uri_parse("https://example.org/docs/a.html")?;       /* Uri: has a scheme; UriError.Scheme / Character / Percent / Host / Port */
let u = base.resolve(uri_ref_parse("../b?v=2")?);               /* UriRef: may be relative */
u.scheme(); u.host() /* ?str */; u.port() /* ?i64 */; u.path(); u.query(); u.fragment(); u.authority(); u.normalise(); u.to_str();
percent_encode(value)                    /* one segment or query value */; percent_decode(part)?
```
Both types are `@private`. Parts keep their percent-encoding; decode after taking apart. Nothing is repaired (no blanks, `\`, non-ASCII); messages do not quote the text.

## tallow.email

`Email` is a `@private newtype` of `str`. `email_parse(text)?` (ASCII) or `email_parse_utf8(text)?` (RFC 6531) are the only ways to one; `e.local()`, `e.domain()`, `e.normalise()` (domain lower case), `"${e}"`. dot-atom local part, two or more labels, RFC 5321 lengths. Refused: comments, quoted strings, `[ip]`, `user@localhost`, `Name <a@b>`, surrounding blanks. `EmailError.NoAt / Local / Domain / Length / NotAscii`.

## tallow.money (ISO 4217)

```tallow
import tallow.money;
let net = money_parse("19.99 EUR")?;     /* MoneyError.UnknownCurrency / Mismatch / Overflow / Syntax / TooFine / Weights */
let tax = net.scale(19, 100, HalfEven)?; /* m * num / den; HalfEven HalfUp Down Up Floor Ceiling; no default */
net.add(tax)?.to_str(); net.times(3)?; net.cmp(tax)?; net.same(tax); net.split(3)?; net.allocate([50, 30, 20])?;
money(1999, currency_parse("EUR")?); money_parse_in("12.3456", currency_custom("GOLD", 4)?)?;
let n = money_minor_in(net, "EUR")? as i64<eur>;   /* compile-time form, with `unit eur;` */
```
`Money` is `@private`: i64 minor units plus currency, no floats, no `+` (E0405).
