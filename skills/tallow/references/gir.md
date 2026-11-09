# GIR and GObject (0.3.0 / 0.6.0)

## Importing

```tallow
import Gtk from gir "Gtk-4.0";
import GLib, Gio from gir;           /* default versions */
let f = Gio.File.new_for_path("/tmp");
let b = Gtk.Button.new_with_label("x");
b.set_label("y");                    /* method sugar from the class hierarchy */
let box = Gtk.Box.new(.vertical, 6); /* enum shorthand when the type is known */
```
GIR XML is read at compile time from `$XDG_DATA_DIRS/gir-1.0` and `/usr/share/gir-1.0` (package `gobject-introspection-devel` plus each library's `-devel`). Missing → E0803. Transfer annotations become ownership (`full`=own, `none`=borrow, `floating` sunk by the parent), `nullable` → `?T`, `throws` → `! GError`.

## Defining GObject types (0.6)

```tallow
@gtype(final)
struct Scanner {
	@prop   root: own str;
	@signal found(entry: borrow Entry);
}
let s = Scanner { root = "." };       /* g_object_new */
s.found.connect(fn(e) { print(e.describe()); });
self.found.emit(e);
```
`@gtype(final|derivable|boxed)`; `@prop` makes a GParamSpec + getter/setter + notify; `@signal` makes `g_signal_new`. `iface` on `@gtype` types is a GInterface; on plain types a static vtable ("dictionary"). `@specialize` opts into per-type copies.

## Emitting

`tallow render lib.tlw -H lib.h --gir Lib-1.0.gir` writes a header and a GIR file from the signatures; `g-ir-compiler` validates it in tests.
