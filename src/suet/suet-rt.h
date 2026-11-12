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
void      suet_caps_defer(GPtrArray *caps);
gboolean  suet_caps_kernel(void);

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

/* ---- host bindings (suet-host.c; libtallow-suet's host functions,
 * calls and values) ---- */

typedef struct _SuetHost SuetHost;

/* the library's side of a SuetHost: `owner` is its TallowSuet */
typedef gboolean (*SuetHostInvoke)(gpointer owner, const gchar *symbol, const GValue *args, guint n_args,
                                   GValue *result, GError **error);
typedef gboolean (*SuetHostOutput)(gpointer owner, const gchar *text, gboolean is_error);
typedef void     (*SuetHostWrap)(gpointer owner, gint64 root, gint64 type_index, const gchar *type_name, GValue *out);
typedef gint64   (*SuetHostUnwrap)(gpointer owner, const GValue *value, gint64 *type_index, GError **error);

SuetHost *suet_host_new(void);
SuetHost *suet_host_ref(SuetHost *h);
void      suet_host_unref(SuetHost *h);
void      suet_host_set_owner(SuetHost *h, gpointer owner, SuetHostInvoke invoke, SuetHostOutput output,
                              SuetHostWrap wrap, SuetHostUnwrap unwrap);
void      suet_host_bind(SuetHost *h, const gchar *symbol);
gboolean  suet_host_bound(SuetHost *h, const gchar *symbol);
GPtrArray *suet_host_symbols(SuetHost *h);
gboolean  suet_host_wants_output(SuetHost *h);
void      suet_host_output(SuetHost *h, const gchar *text, gboolean is_error);

/* the staged values: a call's arguments (either way), then its result */
void      suet_host_clear(SuetHost *h);
GValue   *suet_host_vals(SuetHost *h, guint *n);
void      suet_host_stage(SuetHost *h, const GValue *value);
void      suet_host_take_result(SuetHost *h, GValue *out);
gint64    suet_host_count(SuetHost *h);
void      suet_host_set_want(SuetHost *h, const gchar *want);
const gchar *suet_host_want(SuetHost *h);
const gchar *suet_host_problem(SuetHost *h);
void      suet_host_set_problem(SuetHost *h, const gchar *msg);
void      suet_host_put_int(SuetHost *h, gint64 v, gboolean is_u64);
void      suet_host_put_f64(SuetHost *h, gdouble v);
void      suet_host_put_bool(SuetHost *h, gboolean v);
void      suet_host_put_str(SuetHost *h, const gchar *s);
void      suet_host_put_strv(SuetHost *h, GPtrArray *xs);
void      suet_host_put_null(SuetHost *h);
void      suet_host_put_built(SuetHost *h);
void      suet_host_put_root(SuetHost *h, gint64 root, gint64 type_index, const gchar *type_name);
const gchar *suet_host_kind(SuetHost *h, gint64 i);
const gchar *suet_host_type_name(SuetHost *h, gint64 i);
gint64    suet_host_get_int(SuetHost *h, gint64 i);
gdouble   suet_host_get_f64(SuetHost *h, gint64 i);
gboolean  suet_host_get_bool(SuetHost *h, gint64 i);
gchar    *suet_host_get_str(SuetHost *h, gint64 i);
GPtrArray *suet_host_get_strv(SuetHost *h, gint64 i);
GVariant *suet_host_get_variant(SuetHost *h, gint64 i);
gint64    suet_host_get_root(SuetHost *h, gint64 i);
gint64    suet_host_root_type(SuetHost *h);

/* calling the host */
gboolean  suet_host_invoke(SuetHost *h, const gchar *symbol);
const gchar *suet_host_err_message(SuetHost *h);
gint64    suet_host_err_code(SuetHost *h);
gint64    suet_host_err_domain(SuetHost *h);
GError   *suet_host_steal_error(SuetHost *h);

/* building a GVariant from a VM value */
void      suet_gvb_begin(SuetHost *h);
void      suet_gvb_open(SuetHost *h, const gchar *type);
void      suet_gvb_close(SuetHost *h);
void      suet_gvb_int(SuetHost *h, const gchar *gv, gint64 v);
void      suet_gvb_f64(SuetHost *h, gdouble v);
void      suet_gvb_bool(SuetHost *h, gboolean v);
void      suet_gvb_str(SuetHost *h, const gchar *s);
GVariant *suet_gvb_take(SuetHost *h);

/* reading a GVariant into a VM value */
gboolean  suet_gv_is(GVariant *v, const gchar *type);
gchar    *suet_gv_type(GVariant *v);
gint64    suet_gv_n(GVariant *v);
GVariant *suet_gv_child(GVariant *v, gint64 i);
GVariant *suet_gv_maybe(GVariant *v);
GVariant *suet_gv_lookup(GVariant *v, const gchar *key);
gint64    suet_gv_int(GVariant *v);
gdouble   suet_gv_f64(GVariant *v);
gboolean  suet_gv_bool(GVariant *v);
gchar    *suet_gv_str(GVariant *v);

G_END_DECLS

#endif /* SUET_RT_H */
