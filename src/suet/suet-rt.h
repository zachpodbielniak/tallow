/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * suet-rt.h - the C side of suet, the Tallow bytecode VM.
 *
 * TALLOW: Tallow Ain't Like Lame Obsolete Wrappers.
 *
 * SuetFfi, the driver's foreign-call engine (called from
 * src/compiler/suet/driver.tlw): a handle table for C pointers the VM
 * refers to by number, and calls of runtime, C and GIR functions through
 * libffi (symbols from the generated dispatch table, GIR typelibs via
 * libgirepository, or dlsym); and the GIR property accessors the dispatch
 * table lists. The rest of suet's C side is in its Tallow modules
 * (rt.tlw, host.tlw); docs/compiler/suet.org describes them.
 */

#ifndef SUET_RT_H
#define SUET_RT_H

#include <glib.h>
#include <glib-object.h>

G_BEGIN_DECLS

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

gchar    *suet_ffi_panicked(SuetFfi *f);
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
gint64    suet_ffi_handle_bytes(SuetFfi *f);
gint64    suet_ffi_handle_size(SuetFfi *f, gint64 h);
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

/* ---- uuid: a uuid is its canonical text on suet ---- */

gchar    *suet_uuid_v7(void);
gint64    suet_uuid_version(const gchar *text);
gint64    suet_uuid_variant(const gchar *text);
gchar    *suet_uuid_parse(const gchar *text, GError **error);
gchar    *suet_uuid_v7_from(gint64 unix_ts_ms, GArray *rand);
GArray   *suet_uuid_bytes(const gchar *text);
TlwOptI64 suet_uuid_unix_ts_ms(const gchar *text);

G_END_DECLS

#endif /* SUET_RT_H */
