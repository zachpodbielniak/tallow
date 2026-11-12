/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * suet-rt.h - the C side of suet, the Tallow bytecode VM.
 *
 * TALLOW: Tallow Ain't Like Lame Obsolete Wrappers.
 *
 * Two kinds of helpers, both called from the Tallow sources under
 * src/compiler/suet/:
 *
 *   pure    arithmetic that must wrap instead of overflowing, float bit
 *           casts and interpolation formatting; the VM's `step` calls them
 *           (they touch nothing but their arguments)
 *   effects SuetFfi, the driver's foreign-call engine: a handle table for
 *           C pointers the VM refers to by number, and calls of runtime,
 *           C and GIR functions through libffi (symbols from the generated
 *           dispatch table, GIR typelibs via libgirepository, or dlsym)
 *
 * docs/compiler/suet.org describes both.
 */

#ifndef SUET_RT_H
#define SUET_RT_H

#include <glib.h>
#include <glib-object.h>

G_BEGIN_DECLS

/* ---- pure helpers for the VM ---- */

gint64    suet_f64_bits(gdouble v);
gdouble   suet_bits_f64(gint64 v);
gint64    suet_arith(gint64 op, gint64 a, gint64 b);
gboolean  suet_cmpu(gint64 op, gint64 a, gint64 b);
gint64    suet_trunc(gint64 v, gint64 bits, gint64 is_signed);
gdouble   suet_u2f(gint64 v);
gint64    suet_f2i(gdouble v, gboolean is_unsigned);
gchar    *suet_fmt_int(gint64 v, gint64 kind, const gchar *spec);
gchar    *suet_fmt_f64(gdouble v, const gchar *spec);
gchar    *suet_fmt_str(const gchar *s, const gchar *spec);

/* ---- terminal ---- */

gchar    *suet_read_line(const gchar *prompt);
gboolean  suet_stdin_is_tty(void);
void      suet_flush(void);
G_GNUC_NORETURN void suet_abort_panic(const gchar *message);
G_GNUC_NORETURN void suet_exit(gint64 code);
gchar    *suet_self_dir(void);

/* ---- capabilities ---- */

gchar    *suet_abs_path(const gchar *path);
gboolean  suet_caps_apply(GPtrArray *caps);

/* ---- foreign calls ---- */

typedef struct _SuetFfi SuetFfi;

SuetFfi  *suet_ffi_new(void);
void      suet_ffi_free(SuetFfi *f);
gboolean  suet_ffi_known(SuetFfi *f, const gchar *cname);

void      suet_ffi_begin(SuetFfi *f);
void      suet_ffi_arg_int(SuetFfi *f, const gchar *kind, gint64 v);
void      suet_ffi_arg_f64(SuetFfi *f, const gchar *kind, gdouble v);
void      suet_ffi_arg_str(SuetFfi *f, const gchar *s, gboolean owned);
void      suet_ffi_arg_null(SuetFfi *f);
void      suet_ffi_arg_strv(SuetFfi *f, GPtrArray *xs, gboolean owned);
void      suet_ffi_arg_cstrv(SuetFfi *f, GPtrArray *xs);
void      suet_ffi_arg_bytes(SuetFfi *f, GArray *xs);
void      suet_ffi_arg_i64v(SuetFfi *f, GArray *xs, gboolean owned);
gboolean  suet_ffi_arg_handle(SuetFfi *f, gint64 h, gboolean steal);

gboolean  suet_ffi_call(SuetFfi *f, const gchar *cname, const gchar *ns, const gchar *version, const gchar *ret,
                        gboolean fallible, const gchar *free_fn, gboolean sink);
const gchar *suet_ffi_error(SuetFfi *f);

gboolean  suet_ffi_failed(SuetFfi *f);
const gchar *suet_ffi_err_message(SuetFfi *f);
gint64    suet_ffi_err_code(SuetFfi *f);
gint64    suet_ffi_err_domain(SuetFfi *f);

gint64    suet_ffi_ret_int(SuetFfi *f);
gdouble   suet_ffi_ret_f64(SuetFfi *f);
gboolean  suet_ffi_ret_has(SuetFfi *f);
gchar    *suet_ffi_ret_str(SuetFfi *f);
GPtrArray *suet_ffi_ret_strv(SuetFfi *f);
GArray   *suet_ffi_ret_ints(SuetFfi *f);
gint64    suet_ffi_ret_handle(SuetFfi *f);

gint64    suet_ffi_handles(SuetFfi *f);
void      suet_ffi_release_unmarked(SuetFfi *f, GArray *live);
gint64    suet_ffi_enum_lookup(SuetFfi *f, const gchar *ns, const gchar *version, const gchar *type_name,
                               const gchar *member);

/* ---- GIR properties ---- */

gint64    suet_prop_get_int(GObject *o, const gchar *name);
gboolean  suet_prop_get_bool(GObject *o, const gchar *name);
gdouble   suet_prop_get_f64(GObject *o, const gchar *name);
gchar    *suet_prop_get_str(GObject *o, const gchar *name);
GObject  *suet_prop_get_obj(GObject *o, const gchar *name);
void      suet_prop_set_int(GObject *o, const gchar *name, gint64 value);
void      suet_prop_set_bool(GObject *o, const gchar *name, gboolean value);
void      suet_prop_set_f64(GObject *o, const gchar *name, gdouble value);
void      suet_prop_set_str(GObject *o, const gchar *name, const gchar *value);
void      suet_prop_set_obj(GObject *o, const gchar *name, GObject *value);

G_END_DECLS

#endif /* SUET_RT_H */
