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
- Ownership: `full` = own (auto-unref via a generated `tlw_cleanup_<CType>`), `none` = borrow, `floating` = borrowed, sunk by its container. `nullable` → `?T`, `throws` → `! GError` (use `?`; a scalar result comes back directly, `gboolean` → `()`). `GLib.PtrArray` of utf8 ↔ `[str]` (0.12; borrowed param, `own` for transfer full).
- Methods resolve on the class, its parents and interfaces; the receiver is cast in C.
- `.member` needs a known expected type, else E0406; a wrong member is E0306.
- `tallow build` links each repository's `<package>` via pkg-config (`gtk4`). With `render`, add the flags yourself.
- Signals (0.5): `button.clicked.connect(\[weak label](btn) { .. })`; see closures.md. `app.run(args)` on GApplication subclasses.
- **Not imported yet** (a left-out function is E0301 unknown name, a left-out method E0308): out params, callback params, C arrays/GArray/GList/other PtrArrays, property reads without a getter (later; use the getter); varargs/gpointer → never (use `inline c`).

## Emitting (works now)

`tallow render lib.tlw -o lib.c -H lib.h --gir Lib-1.0.gir` writes a header with GTK-Doc transfer/nullable annotations and a GIR file (namespace = file name, prefix = module `prefix`). Validate: `g-ir-compiler Lib-1.0.gir -o Lib-1.0.typelib`. Test pattern: `tests/corpus/gir/lib_shapes.tlw` + `.consumer.c`. A `@gtype` class is emitted as an opaque `<record>` (no `<class>`/props/signals in the GIR yet); a scalar `! GError` fn is `gboolean` + `out` param.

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
`@gtype(final|derivable|boxed)`; `@prop` → GParamSpec + getter/setter + notify; `@signal` → `g_signal_new`. `iface` on `@gtype` types is a GInterface; on plain types a static dictionary. `@specialize` opts into per-type copies.
