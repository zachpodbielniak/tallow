# GIR and GObject (GIR 0.3 / @gtype 0.6)

Full mapping: `docs/reference/gir.org`.

## Importing (works now)

```tallow
import Gtk from gir "Gtk-4.0";       /* exact version */
import GLib, Gio from gir;           /* newest installed version */

let f = Gio.File.new_for_path("/");  /* constructor, own (transfer full) */
print(f.get_basename() ?? "?");      /* method sugar; nullable -> ?str */
let k = f.query_file_type(.none, none);   /* flags shorthand; nullable arg = none */
match k { .directory => .., _ => .. }     /* enum shorthand in patterns */
let b = Gtk.Box.new(.vertical, 6);
b.append(Gtk.Label.new("x"));        /* subclass upcast is automatic */
print("${GLib.get_monotonic_time() > 0}");  /* namespace function */
```
- Search path: `TALLOW_GIR_PATH`, then `$XDG_DATA_DIRS/gir-1.0`, `/usr/local/share/gir-1.0`, `/usr/share/gir-1.0`. Missing → E0803 (install the `-devel` package; `glib2-devel` has GLib/GObject/Gio).
- Ownership: `full` = own (auto-unref via a generated `tlw_cleanup_<CType>`), `none` = borrow; a constructor's `none` object and any `none` GVariant may be floating, so they are ref_sunk and owned (0.14). `nullable` → `?T`, `throws` → `! GError` (use `?`; a scalar result comes back directly, `gboolean` too: `kf.get_boolean(g, k)?`; failure is the GError, never the value). `GLib.PtrArray` of utf8 ↔ `[str]` (0.12; borrowed param, `own` for transfer full).
- Methods resolve on the class, its parents and interfaces; the receiver is cast in C.
- `.member` needs a known expected type, else E0406; a wrong member is E0306.
- `tallow build` links each repository's `<package>` via pkg-config (`gtk4`). With `render`, add the flags yourself.
- Signals (0.5): `button.clicked.connect(\[weak label](btn) { .. })`; see closures.md. `app.run(args)` on GApplication subclasses.
- Out params (0.13.4) are results: one alone (`b.get_data()` → `[u8]`), else a tuple, C result first (`let (start, end) = buf.get_bounds();`, `let (y, m, d) = t.get_ymd();`, `match f.load_contents(none) { ok (data, etag) => .. }`). A throwing gboolean beside outs is dropped. With a real C result, optional outs that are not array lengths are passed NULL (0.14: `kf.get_groups()` is `own [str]`, `v.get_string()` a str). `transfer full` outs are `own`; caller-allocated records (`Gtk.TextIter`) come back owned (copy method / `g_boxed_copy`).
- C arrays (0.13.4): `[str]` or `[scalar]` in and out; length params vanish (`GLib.Bytes.new(xs)`, `GLib.Variant.new_strv(xs)`, `app.set_accels_for_action(name, ["<Control>s"])`); results are copied into owned arrays; an empty input array is passed as a valid empty buffer, never NULL (0.25.1; `none` is NULL). Counted text (a gchar array with a length, or since GLib 2.90's unannotated GIR a utf8 param followed by a gssize `<name>_len`/`<name>_length`) is one `str`, length passed via strlen (`re.replace_eval(s, 0, ..)`, `GLib.strstr_len(hay, "st")`). Optional inout params are passed NULL (`Gst.init()`). Scalar aliases resolve (`Gst.ClockTime` = u64). Boxed records ride futures (async.md / language.md).
- Callbacks (0.14): a `<callback>` param takes a fn value, `GLib.idle_add(0, \[var n = 0]() { n += 1; return n < 3; })`, `re.replace_eval(s, 0, .default, \(m, res) { .. })?`; user data/destroy vanish; trampoline per callback type; scope call/notified/async/forever sets the closure's lifetime. Shadowing functions take the shadowed name (`g_idle_add_full` = `GLib.idle_add`).
- `shadows="f"` (0.14): the function takes the name it shadows (`g_idle_add_full` is `GLib.idle_add`). Where a later release added the annotation, older GIRs get it from `gir_late_shadows` (0.35.6): `GLibUnix.signal_add(0, signum, \() { .. })` is `g_unix_signal_add_full` on GLib 2.80+, not only on 2.86+. It is a table, not a rule on names: most `X_full` functions keep their suffix (`GLib.mkstemp_full`).
- Containers (0.14): GList/GSList/GPtrArray of strings or objects ↔ `[T]` (results owned, elements moved/copied per transfer; a `[T]` arg becomes a temp GList), string-keyed GHashTable ↔ `{str: V}`, GArray of scalars ↔ `[T]`.
- Properties (0.14): `obj.prop` = g_object_get (str/objects owned and `?T`), `obj.prop = v` = g_object_set; read-only/construct-only = E0207. Works on parents/interfaces and @gtype subclasses of GIR classes.
- (0.48) Borrowed results end with the next call that may change the object: `.dup()` / `.ref()` at the getter when it is used later ([ownership.md](ownership.md)).
- **Not imported yet** (a left-out function is E0301 unknown name, a left-out method E0308): non-optional inout, callbacks without one user-data param or with out/owned params, containers of other elements, `transfer full` input arrays, caller-allocated out arrays; varargs/gpointer → never (use `inline c`). Details: docs/reference/gir.org#outs, #callbacks.

## Emitting (works now)

`tallow render lib.tlw -o lib.c -H lib.h --gir Lib-1.0.gir` writes a header with GTK-Doc transfer/nullable annotations and a GIR file (namespace = file name, prefix = module `prefix`). The header has every module's types but only the root module's functions (0.41.0; `--export-imports` adds the imported modules'). Validate: `g-ir-compiler Lib-1.0.gir -o Lib-1.0.typelib`. Test pattern: `tests/corpus/gir/lib_shapes.tlw` + `.consumer.c`. Since 0.14 `@gtype` classes are full `<class>`es (parent, GType, props + getters/setters, signals, interfaces, fns taking the class first as methods), `@gtype iface` an `<interface>`, `@gtype(boxed)` a boxed `<record>` (test: tests/corpus/gir/lib_zoo.tlw); a scalar `! GError` fn is `gboolean` + `out` param. A unit-carrying param/result/prop (0.35) is the plain number with `<attribute name="tallow.unit" value="m/s"/>` before its `<type>` (kept in the typelib).

## Defining GObject types (tallow 0.6)

```tallow
@gtype(final)
struct Scanner {
	@prop root: own str,
	@signal found(path: str);
}
/* GType names need 3+ chars (E0420); emitting a signal with a result is E0209 */
let s = Scanner { root = "." };       /* scanner_new: g_object_new + fields */
s.root = "/tmp";                      /* scanner_set_root: notify */
s.found.connect(\(sc, p) { print(p); });
s.found.emit("x");                    /* g_signal_emit */
```
`@gtype(final|derivable|boxed)`; `@prop` → GParamSpec + getter/setter + notify (types: str, i64, int, u32, u64, bool, f32, f64, enums, own [str], @gtype objects, boxed); `@signal` → `g_signal_new`. `iface` on `@gtype` types is a GInterface; on plain types a static dictionary. `@specialize` opts into per-type copies.

## Library APIs (0.27) — a hand-written-GObject-library C API from Tallow

- `@gtype type Mode = A | B;` → GEnum (`prefix_mode_get_type`, `PREFIX_TYPE_MODE`, nicks = kebab variant names); `@prop m: Mode` → `g_param_spec_enum`.
- `@gerror type E = Failed | Io;` → `PREFIX_E` macro, `prefix_e_quark()` (`G_DEFINE_QUARK(prefix-e-quark, ..)`); `E.Io.error(msg)` → owned GError; `e.matches(E.Io)`.
- `@gtype(final, opaque)` → `G_DECLARE_FINAL_TYPE(PrefixX, prefix_x, PREFIX, X, GObject)` + `PREFIX_TYPE_X`, fields only in the .c, ctor static `prefix_x__new` (write your own `x_new`). `@gtype(boxed, private_new)`: public fields, static ctor; `@gtype(boxed, opaque)` hides fields. `opaque` on derivable: E0209 (not yet).
- `@gtype(boxed, refcounted[, opaque])` (0.28) → `x_ref` / `x_unref` (atomic, param named after the type's last word) instead of `_copy` / `_free`; `G_DEFINE_BOXED_TYPE(X, x, x_ref, x_unref)`; fields may be any owned type; `t.ref()`; `@internal fn x_finalize(self: X)` runs at the last unref before the fields are freed (wrong shape: E0209; `refcounted` on a class: E0209).
- Exported functions with C-only signatures (out params, `const gchar * const *`, function pointers, `GValue` arrays): a top-level `inline c { .. }` block in the module (0.28; inline.md), declared in a hand-written header beside the `--public-header` one.
- Field defaults `f: T = expr` (final/derivable only): set in instance init (also for `g_object_new`), left out of the ctor and of struct literals (giving one: E0209); literal → pspec default.
- `@prop(readonly) f: T`: G_PARAM_READABLE, static setter; assigning outside the module: E0207.
- Accessor override: a module fn named `class_get_prop` / `class_set_prop` replaces the generated one (same C name; set_property calls it; inside, `self.prop = v` stores the field). `self.notify.emit("prop")` (literal naming a prop) → `g_object_notify`.
- `@signal s(error: GError)` → `G_TYPE_ERROR`.
- `@internal fn` → static, not in headers/GIR. `@error_result(-1) fn f() -> int ! GError` → `gint f(.., GError **)` returning -1 on failure.
- Doc comments (slash + two stars) before fns/types/fields/variants/signals → GTK-Doc in `--public-header FILE` (root module only, opaque types declared, no internals); a block starting `c_name: (skip)` keeps its own name line. `-H` unchanged (everything).
- tallow's `--gir` also writes enum GTypes, error domains, `<constructor>`s for `class_new..`, `[str]`/`[Rec]` as `GLib.PtrArray`, read-only props.
- Example: `tests/corpus/gir/lib_api.tlw` (+ `.consumer.c`), `src/compiler/libtallow/lib.tlw` (libtallow itself).
