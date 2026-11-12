/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * suet-host.c - SuetHost: the C side of suet's host bindings.
 *
 * TALLOW: Tallow Ain't Like Lame Obsolete Wrappers.
 *
 * libtallow-suet lets an application bind `extern fn` symbols to its own
 * functions, call a loaded program's functions with arguments and keep VM
 * values (docs/reference/libtallow-suet.org). The marshalling itself is
 * Tallow (src/compiler/suet/host.tlw), which knows the VM's values and
 * types; this file is what that code needs from C:
 *
 *   - the set of bound symbols and the library's callbacks (calling a
 *     host function, routing output, wrapping and unwrapping the boxed
 *     TallowSuetValue), so the driver, which also runs in the tallow-suet
 *     program, never links against the library;
 *   - a staging area of GValues: a call's arguments in either direction,
 *     and then its result;
 *   - a GVariantBuilder stack to build a GVariant from a VM value, and
 *     readers of a GVariant to make a VM value from one.
 *
 * The tallow-suet program makes an empty SuetHost (no bound symbols, no
 * owner): every call into it is then a no-op.
 */

#include <string.h>
#include <glib-object.h>
#include "suet-rt.h"

struct _SuetHost
{
	gint              ref_count;
	/* bound symbol -> itself */
	GHashTable       *symbols;
	/* the library's TallowSuet and its callbacks (NULL in tallow-suet) */
	gpointer          owner;
	SuetHostInvoke    invoke;
	SuetHostOutput    output;
	SuetHostWrap      wrap;
	SuetHostUnwrap    unwrap;
	/* the staged GValues */
	GArray           *vals;
	/* how a call's result is wanted: "natural", "variant" or "value" */
	gchar            *want;
	/* why the last staging or unwrapping failed */
	gchar            *problem;
	/* the type index of the last unwrapped value */
	gint64            root_type;
	/* the last host function's error */
	GError           *error;
	/* building a GVariant: open builders, and the finished value */
	GPtrArray        *builders;
	GVariant         *built;
};

/* clear one staged GValue (the array's clear function) */
static void
clear_value(
	gpointer    p
){
	GValue *v;

	v = (GValue *)p;
	if (G_IS_VALUE(v))
		g_value_unset(v);
}

/**
 * suet_host_new:
 *
 * Returns: (transfer full): an empty host table: no bound symbols, no owner
 */
SuetHost *
suet_host_new(
	void
){
	SuetHost *h;

	h = g_new0(SuetHost, 1);
	h->ref_count = 1;
	h->symbols = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	h->vals = g_array_new(FALSE, TRUE, sizeof(GValue));
	g_array_set_clear_func(h->vals, clear_value);
	h->want = g_strdup("natural");
	h->builders = g_ptr_array_new();
	h->root_type = -1;
	return h;
}

/**
 * suet_host_ref:
 * @h: a host table
 *
 * Returns: (transfer full): @h
 */
SuetHost *
suet_host_ref(
	SuetHost   *h
){
	g_atomic_int_inc(&h->ref_count);
	return h;
}

/* drop the open builders and the built value */
static void
gvb_reset(
	SuetHost   *h
){
	guint i;

	for (i = h->builders->len; i > 0; i--)
		g_variant_builder_unref((GVariantBuilder *)g_ptr_array_index(h->builders, i - 1));
	g_ptr_array_set_size(h->builders, 0);
	g_clear_pointer(&h->built, g_variant_unref);
}

/**
 * suet_host_unref:
 * @h: (transfer full): a host table
 */
void
suet_host_unref(
	SuetHost   *h
){
	if (h == NULL || !g_atomic_int_dec_and_test(&h->ref_count))
		return;
	gvb_reset(h);
	g_ptr_array_unref(h->builders);
	g_hash_table_unref(h->symbols);
	g_array_unref(h->vals);
	g_free(h->want);
	g_free(h->problem);
	g_clear_error(&h->error);
	g_free(h);
}

/**
 * suet_host_set_owner:
 * @h: a host table
 * @owner: the library object the callbacks get
 * @invoke: calls a bound host function
 * @output: routes the program's output (returns %TRUE when it took it)
 * @wrap: makes a boxed value of a root
 * @unwrap: the root of a boxed value
 */
void
suet_host_set_owner(
	SuetHost       *h,
	gpointer        owner,
	SuetHostInvoke  invoke,
	SuetHostOutput  output,
	SuetHostWrap    wrap,
	SuetHostUnwrap  unwrap
){
	h->owner = owner;
	h->invoke = invoke;
	h->output = output;
	h->wrap = wrap;
	h->unwrap = unwrap;
}

/**
 * suet_host_bind:
 * @h: a host table
 * @symbol: an `extern fn` C symbol the host implements
 */
void
suet_host_bind(
	SuetHost       *h,
	const gchar    *symbol
){
	g_hash_table_replace(h->symbols, g_strdup(symbol), NULL);
}

/**
 * suet_host_bound:
 * @h: a host table
 * @symbol: a C symbol
 *
 * Returns: whether the host implements @symbol
 */
gboolean
suet_host_bound(
	SuetHost       *h,
	const gchar    *symbol
){
	return h->invoke != NULL && g_hash_table_contains(h->symbols, symbol);
}

/**
 * suet_host_symbols:
 * @h: a host table
 *
 * Returns: (transfer full) (element-type utf8): the bound symbols
 */
GPtrArray *
suet_host_symbols(
	SuetHost   *h
){
	GPtrArray *out;
	GHashTableIter it;
	gpointer key;

	out = g_ptr_array_new_with_free_func(g_free);
	g_hash_table_iter_init(&it, h->symbols);
	while (g_hash_table_iter_next(&it, &key, NULL))
		g_ptr_array_add(out, g_strdup((const gchar *)key));
	return out;
}

/**
 * suet_host_wants_output:
 * @h: a host table
 *
 * Returns: whether the host routes the program's output itself
 */
gboolean
suet_host_wants_output(
	SuetHost   *h
){
	return h->output != NULL && h->output(h->owner, NULL, FALSE);
}

/**
 * suet_host_output:
 * @h: a host table
 * @text: what the program printed (with its newline, if any)
 * @is_error: printed to stderr
 */
void
suet_host_output(
	SuetHost       *h,
	const gchar    *text,
	gboolean        is_error
){
	if (h->output != NULL)
		h->output(h->owner, text, is_error);
}

/* ---- staging ---- */

/**
 * suet_host_clear:
 * @h: a host table
 *
 * Empties the staged values.
 */
void
suet_host_clear(
	SuetHost   *h
){
	g_array_set_size(h->vals, 0);
}

/**
 * suet_host_vals:
 * @h: a host table
 * @n: (out): how many
 *
 * Returns: (transfer none) (array length=n): the staged values
 */
GValue *
suet_host_vals(
	SuetHost   *h,
	guint      *n
){
	*n = h->vals->len;
	return (GValue *)(gpointer)h->vals->data;
}

/* a new zeroed slot at the end of the staged values */
static GValue *
slot(
	SuetHost   *h
){
	g_array_set_size(h->vals, h->vals->len + 1);
	return &g_array_index(h->vals, GValue, h->vals->len - 1);
}

/**
 * suet_host_stage:
 * @h: a host table
 * @value: a value to stage (copied; an unset one stays unset)
 */
void
suet_host_stage(
	SuetHost       *h,
	const GValue   *value
){
	GValue *v;

	v = slot(h);
	if (value != NULL && G_IS_VALUE(value)) {
		g_value_init(v, G_VALUE_TYPE(value));
		g_value_copy(value, v);
	}
}

/**
 * suet_host_take_result:
 * @h: a host table
 * @out: (out caller-allocates): receives the first staged value (left
 *   unset when there is none or it is unset)
 *
 * Moves the result of a call out of the staging area.
 */
void
suet_host_take_result(
	SuetHost   *h,
	GValue     *out
){
	GValue *v;

	if (h->vals->len == 0)
		return;
	v = &g_array_index(h->vals, GValue, 0);
	if (G_IS_VALUE(v)) {
		*out = *v;
		memset(v, 0, sizeof(GValue));
	}
	suet_host_clear(h);
}

/**
 * suet_host_count:
 * @h: a host table
 *
 * Returns: how many values are staged
 */
gint64
suet_host_count(
	SuetHost   *h
){
	return (gint64)h->vals->len;
}

/**
 * suet_host_set_want:
 * @h: a host table
 * @want: "natural", "variant" or "value"
 */
void
suet_host_set_want(
	SuetHost       *h,
	const gchar    *want
){
	g_free(h->want);
	h->want = g_strdup(want);
}

/**
 * suet_host_want:
 * @h: a host table
 *
 * Returns: (transfer none): how a call's result is wanted
 */
const gchar *
suet_host_want(
	SuetHost   *h
){
	return h->want;
}

/**
 * suet_host_problem:
 * @h: a host table
 *
 * Returns: (transfer none): why the last unwrap failed ("" if none)
 */
const gchar *
suet_host_problem(
	SuetHost   *h
){
	return h->problem != NULL ? h->problem : "";
}

/**
 * suet_host_set_problem:
 * @h: a host table
 * @msg: (nullable): the problem, or %NULL to clear it
 */
void
suet_host_set_problem(
	SuetHost       *h,
	const gchar    *msg
){
	g_free(h->problem);
	h->problem = g_strdup(msg);
}

/**
 * suet_host_put_int:
 * @h: a host table
 * @v: an integer
 * @is_u64: stage it as a #guint64 (a `u64`) instead of a #gint64
 */
void
suet_host_put_int(
	SuetHost   *h,
	gint64      v,
	gboolean    is_u64
){
	GValue *s;

	s = slot(h);
	if (is_u64) {
		g_value_init(s, G_TYPE_UINT64);
		g_value_set_uint64(s, (guint64)v);
	} else {
		g_value_init(s, G_TYPE_INT64);
		g_value_set_int64(s, v);
	}
}

/**
 * suet_host_put_f64:
 * @h: a host table
 * @v: a float
 */
void
suet_host_put_f64(
	SuetHost   *h,
	gdouble     v
){
	GValue *s;

	s = slot(h);
	g_value_init(s, G_TYPE_DOUBLE);
	g_value_set_double(s, v);
}

/**
 * suet_host_put_bool:
 * @h: a host table
 * @v: a boolean
 */
void
suet_host_put_bool(
	SuetHost   *h,
	gboolean    v
){
	GValue *s;

	s = slot(h);
	g_value_init(s, G_TYPE_BOOLEAN);
	g_value_set_boolean(s, v);
}

/**
 * suet_host_put_str:
 * @h: a host table
 * @s: a string (copied)
 */
void
suet_host_put_str(
	SuetHost       *h,
	const gchar    *s
){
	GValue *v;

	v = slot(h);
	g_value_init(v, G_TYPE_STRING);
	g_value_set_string(v, s);
}

/**
 * suet_host_put_strv:
 * @h: a host table
 * @xs: (element-type utf8): strings (copied into a %NULL-terminated #GStrv)
 */
void
suet_host_put_strv(
	SuetHost   *h,
	GPtrArray  *xs
){
	GValue *v;
	gchar **sv;
	guint i;

	sv = g_new0(gchar *, xs->len + 1);
	for (i = 0; i < xs->len; i++)
		sv[i] = g_strdup((const gchar *)g_ptr_array_index(xs, i));
	v = slot(h);
	g_value_init(v, G_TYPE_STRV);
	g_value_take_boxed(v, sv);
}

/**
 * suet_host_put_null:
 * @h: a host table
 *
 * Stages an unset value (`none`, or `()`).
 */
void
suet_host_put_null(
	SuetHost   *h
){
	(void)slot(h);
}

/**
 * suet_host_put_built:
 * @h: a host table
 *
 * Stages the GVariant just built (suet_gvb_*) as a %G_TYPE_VARIANT value.
 */
void
suet_host_put_built(
	SuetHost   *h
){
	g_autoptr(GVariant) built = NULL;
	GValue *v;

	built = suet_gvb_take(h);
	v = slot(h);
	if (built == NULL)
		return;
	g_value_init(v, G_TYPE_VARIANT);
	g_value_set_variant(v, built);
}

/**
 * suet_host_put_root:
 * @h: a host table
 * @root: the VM's root number of the value
 * @type_index: its marshalling type (Program.tys)
 * @type_name: its Tallow type
 *
 * Stages a boxed value the host keeps (the library's TallowSuetValue).
 */
void
suet_host_put_root(
	SuetHost       *h,
	gint64          root,
	gint64          type_index,
	const gchar    *type_name
){
	GValue *v;

	v = slot(h);
	if (h->wrap != NULL)
		h->wrap(h->owner, root, type_index, type_name, v);
}

/* staged value i, or NULL */
static const GValue *
val_at(
	SuetHost   *h,
	gint64      i
){
	if (i < 0 || (guint64)i >= h->vals->len)
		return NULL;
	return &g_array_index(h->vals, GValue, i);
}

/**
 * suet_host_kind:
 * @h: a host table
 * @i: a staged value
 *
 * Returns: (transfer none): what value @i holds: "unset", "int" (any
 *   integer, enum or char type but #guint64), "u64", "f64" (#gdouble or
 *   #gfloat), "bool", "str" (a string, %NULL being "unset"), "strv",
 *   "variant", "value" (a boxed VM value) or "other"
 */
const gchar *
suet_host_kind(
	SuetHost   *h,
	gint64      i
){
	const GValue *v;
	GType t;

	v = val_at(h, i);
	if (v == NULL || !G_IS_VALUE(v))
		return "unset";
	t = G_VALUE_TYPE(v);
	switch (G_TYPE_FUNDAMENTAL(t)) {
	case G_TYPE_CHAR:
	case G_TYPE_UCHAR:
	case G_TYPE_INT:
	case G_TYPE_UINT:
	case G_TYPE_LONG:
	case G_TYPE_ULONG:
	case G_TYPE_INT64:
	case G_TYPE_ENUM:
	case G_TYPE_FLAGS:
		return "int";
	case G_TYPE_UINT64:
		return "u64";
	case G_TYPE_FLOAT:
	case G_TYPE_DOUBLE:
		return "f64";
	case G_TYPE_BOOLEAN:
		return "bool";
	case G_TYPE_STRING:
		return g_value_get_string(v) != NULL ? "str" : "unset";
	case G_TYPE_VARIANT:
		return g_value_get_variant(v) != NULL ? "variant" : "unset";
	default:
		break;
	}
	if (t == G_TYPE_STRV)
		return g_value_get_boxed(v) != NULL ? "strv" : "unset";
	if (h->unwrap != NULL && G_TYPE_IS_BOXED(t) && h->unwrap(h->owner, v, NULL, NULL) != -2)
		return g_value_get_boxed(v) != NULL ? "value" : "unset";
	return "other";
}

/**
 * suet_host_type_name:
 * @h: a host table
 * @i: a staged value
 *
 * Returns: (transfer none): the #GType name of value @i ("(unset)")
 */
const gchar *
suet_host_type_name(
	SuetHost   *h,
	gint64      i
){
	const GValue *v;

	v = val_at(h, i);
	if (v == NULL || !G_IS_VALUE(v))
		return "(unset)";
	return G_VALUE_TYPE_NAME(v);
}

/**
 * suet_host_get_int:
 * @h: a host table
 * @i: a staged "int" or "u64" value
 *
 * Returns: its value (a #guint64's bits)
 */
gint64
suet_host_get_int(
	SuetHost   *h,
	gint64      i
){
	const GValue *v;
	GValue x = G_VALUE_INIT;
	gint64 r;

	v = val_at(h, i);
	if (v == NULL || !G_IS_VALUE(v))
		return 0;
	switch (G_TYPE_FUNDAMENTAL(G_VALUE_TYPE(v))) {
	case G_TYPE_UINT64:
		return (gint64)g_value_get_uint64(v);
	case G_TYPE_ULONG:
		return (gint64)g_value_get_ulong(v);
	case G_TYPE_ENUM:
		return (gint64)g_value_get_enum(v);
	case G_TYPE_FLAGS:
		return (gint64)g_value_get_flags(v);
	default:
		break;
	}
	g_value_init(&x, G_TYPE_INT64);
	if (!g_value_transform(v, &x))
		return 0;
	r = g_value_get_int64(&x);
	g_value_unset(&x);
	return r;
}

/**
 * suet_host_get_f64:
 * @h: a host table
 * @i: a staged "f64" (or "int") value
 *
 * Returns: its value
 */
gdouble
suet_host_get_f64(
	SuetHost   *h,
	gint64      i
){
	const GValue *v;
	GValue x = G_VALUE_INIT;
	gdouble r;

	v = val_at(h, i);
	if (v == NULL || !G_IS_VALUE(v))
		return 0.0;
	g_value_init(&x, G_TYPE_DOUBLE);
	if (!g_value_transform(v, &x))
		return 0.0;
	r = g_value_get_double(&x);
	g_value_unset(&x);
	return r;
}

/**
 * suet_host_get_bool:
 * @h: a host table
 * @i: a staged "bool" value
 *
 * Returns: its value
 */
gboolean
suet_host_get_bool(
	SuetHost   *h,
	gint64      i
){
	const GValue *v;

	v = val_at(h, i);
	if (v == NULL || !G_VALUE_HOLDS_BOOLEAN(v))
		return FALSE;
	return g_value_get_boolean(v);
}

/**
 * suet_host_get_str:
 * @h: a host table
 * @i: a staged "str" value
 *
 * Returns: (transfer full) (nullable): a copy of its string
 */
gchar *
suet_host_get_str(
	SuetHost   *h,
	gint64      i
){
	const GValue *v;

	v = val_at(h, i);
	if (v == NULL || !G_VALUE_HOLDS_STRING(v))
		return NULL;
	return g_value_dup_string(v);
}

/**
 * suet_host_get_strv:
 * @h: a host table
 * @i: a staged "strv" value
 *
 * Returns: (transfer full) (element-type utf8): its strings
 */
GPtrArray *
suet_host_get_strv(
	SuetHost   *h,
	gint64      i
){
	const GValue *v;
	GPtrArray *out;
	gchar **sv;
	guint k;

	out = g_ptr_array_new_with_free_func(g_free);
	v = val_at(h, i);
	if (v == NULL || !G_VALUE_HOLDS(v, G_TYPE_STRV))
		return out;
	sv = (gchar **)g_value_get_boxed(v);
	for (k = 0; sv != NULL && sv[k] != NULL; k++)
		g_ptr_array_add(out, g_strdup(sv[k]));
	return out;
}

/**
 * suet_host_get_variant:
 * @h: a host table
 * @i: a staged "variant" value
 *
 * Returns: (transfer full) (nullable): its #GVariant
 */
GVariant *
suet_host_get_variant(
	SuetHost   *h,
	gint64      i
){
	const GValue *v;
	GVariant *g;

	v = val_at(h, i);
	if (v == NULL || !G_VALUE_HOLDS_VARIANT(v))
		return NULL;
	g = g_value_get_variant(v);
	return g != NULL ? g_variant_ref_sink(g) : NULL;
}

/**
 * suet_host_get_root:
 * @h: a host table
 * @i: a staged "value" value
 *
 * The root number of a boxed value; -1 when it cannot be used here (it
 * belongs to another TallowSuet or an earlier program: the reason is
 * suet_host_problem()). suet_host_root_type() then has its type.
 *
 * Returns: the root number, or -1
 */
gint64
suet_host_get_root(
	SuetHost   *h,
	gint64      i
){
	const GValue *v;
	g_autoptr(GError) error = NULL;
	gint64 r;

	h->root_type = -1;
	v = val_at(h, i);
	if (v == NULL || h->unwrap == NULL) {
		suet_host_set_problem(h, "not a value of this program");
		return -1;
	}
	r = h->unwrap(h->owner, v, &h->root_type, &error);
	if (r < 0) {
		suet_host_set_problem(h, error != NULL ? error->message : "not a value of this program");
		return -1;
	}
	return r;
}

/**
 * suet_host_root_type:
 * @h: a host table
 *
 * Returns: the type index of the last value suet_host_get_root() unwrapped
 */
gint64
suet_host_root_type(
	SuetHost   *h
){
	return h->root_type;
}

/* ---- calling the host ---- */

/**
 * suet_host_invoke:
 * @h: a host table
 * @symbol: a bound symbol
 *
 * Calls the host function bound to @symbol with the staged values as its
 * arguments. Afterwards the staging area holds its result (one value,
 * unset when the host set none).
 *
 * Returns: %FALSE when the host function failed (its error is kept:
 *   suet_host_err_message())
 */
gboolean
suet_host_invoke(
	SuetHost       *h,
	const gchar    *symbol
){
	GValue result = G_VALUE_INIT;
	gboolean ok;

	g_clear_error(&h->error);
	if (h->invoke == NULL) {
		g_set_error(&h->error, g_quark_from_static_string("suet-host-error-quark"), 1, "no host function %s", symbol);
		return FALSE;
	}
	ok = h->invoke(h->owner, symbol, (const GValue *)(gconstpointer)h->vals->data, h->vals->len, &result, &h->error);
	suet_host_clear(h);
	if (!ok) {
		if (G_IS_VALUE(&result))
			g_value_unset(&result);
		if (h->error == NULL)
			g_set_error(&h->error, g_quark_from_static_string("suet-host-error-quark"), 2, "%s failed", symbol);
		return FALSE;
	}
	g_clear_error(&h->error);
	suet_host_stage(h, &result);
	if (G_IS_VALUE(&result))
		g_value_unset(&result);
	return TRUE;
}

/**
 * suet_host_err_message:
 * @h: a host table
 *
 * Returns: (transfer none): the message of the last host function's error
 */
const gchar *
suet_host_err_message(
	SuetHost   *h
){
	return h->error != NULL ? h->error->message : "";
}

/**
 * suet_host_err_code:
 * @h: a host table
 *
 * Returns: the code of the last host function's error
 */
gint64
suet_host_err_code(
	SuetHost   *h
){
	return h->error != NULL ? h->error->code : 0;
}

/**
 * suet_host_err_domain:
 * @h: a host table
 *
 * Returns: the domain quark of the last host function's error
 */
gint64
suet_host_err_domain(
	SuetHost   *h
){
	return h->error != NULL ? (gint64)h->error->domain : 0;
}

/**
 * suet_host_steal_error:
 * @h: a host table
 *
 * Returns: (transfer full) (nullable): the last host function's error
 */
GError *
suet_host_steal_error(
	SuetHost   *h
){
	return g_steal_pointer(&h->error);
}

/* ---- building a GVariant ---- */

/**
 * suet_gvb_begin:
 * @h: a host table
 *
 * Starts building a new GVariant.
 */
void
suet_gvb_begin(
	SuetHost   *h
){
	gvb_reset(h);
}

/* add a finished value to the open builder, or make it the result */
static void
gvb_add(
	SuetHost   *h,
	GVariant   *v
){
	if (h->builders->len == 0) {
		g_clear_pointer(&h->built, g_variant_unref);
		h->built = g_variant_ref_sink(v);
		return;
	}
	g_variant_builder_add_value((GVariantBuilder *)g_ptr_array_index(h->builders, h->builders->len - 1), v);
}

/**
 * suet_gvb_open:
 * @h: a host table
 * @type: a container type: an array, a maybe, a tuple, a dictionary
 *   entry or "v"
 */
void
suet_gvb_open(
	SuetHost       *h,
	const gchar    *type
){
	g_ptr_array_add(h->builders, g_variant_builder_new(G_VARIANT_TYPE(type)));
}

/**
 * suet_gvb_close:
 * @h: a host table
 *
 * Ends the innermost open container.
 */
void
suet_gvb_close(
	SuetHost   *h
){
	GVariantBuilder *b;

	if (h->builders->len == 0)
		return;
	b = (GVariantBuilder *)g_ptr_array_steal_index(h->builders, h->builders->len - 1);
	gvb_add(h, g_variant_builder_end(b));
	g_variant_builder_unref(b);
}

/**
 * suet_gvb_int:
 * @h: a host table
 * @gv: the integer's GVariant type ("y", "n", "q", "i", "u", "x", "t")
 * @v: its value
 */
void
suet_gvb_int(
	SuetHost       *h,
	const gchar    *gv,
	gint64          v
){
	GVariant *x;

	switch (gv[0]) {
	case 'y':
		x = g_variant_new_byte((guchar)v);
		break;
	case 'n':
		x = g_variant_new_int16((gint16)v);
		break;
	case 'q':
		x = g_variant_new_uint16((guint16)v);
		break;
	case 'i':
		x = g_variant_new_int32((gint32)v);
		break;
	case 'u':
		x = g_variant_new_uint32((guint32)v);
		break;
	case 't':
		x = g_variant_new_uint64((guint64)v);
		break;
	default:
		x = g_variant_new_int64(v);
		break;
	}
	gvb_add(h, x);
}

/**
 * suet_gvb_f64:
 * @h: a host table
 * @v: a double
 */
void
suet_gvb_f64(
	SuetHost   *h,
	gdouble     v
){
	gvb_add(h, g_variant_new_double(v));
}

/**
 * suet_gvb_bool:
 * @h: a host table
 * @v: a boolean
 */
void
suet_gvb_bool(
	SuetHost   *h,
	gboolean    v
){
	gvb_add(h, g_variant_new_boolean(v));
}

/**
 * suet_gvb_str:
 * @h: a host table
 * @s: a string
 */
void
suet_gvb_str(
	SuetHost       *h,
	const gchar    *s
){
	gvb_add(h, g_variant_new_string(s));
}

/**
 * suet_gvb_take:
 * @h: a host table
 *
 * Returns: (transfer full) (nullable): the value built, or %NULL when
 *   building did not finish
 */
GVariant *
suet_gvb_take(
	SuetHost   *h
){
	GVariant *v;

	if (h->builders->len > 0) {
		gvb_reset(h);
		return NULL;
	}
	v = g_steal_pointer(&h->built);
	return v;
}

/* ---- reading a GVariant ---- */

/**
 * suet_gv_is:
 * @v: a value
 * @type: a GVariant type string
 *
 * Returns: whether @v has type @type
 */
gboolean
suet_gv_is(
	GVariant       *v,
	const gchar    *type
){
	if (!g_variant_type_string_is_valid(type))
		return FALSE;
	return g_variant_is_of_type(v, G_VARIANT_TYPE(type));
}

/**
 * suet_gv_type:
 * @v: a value
 *
 * Returns: (transfer full): its type string
 */
gchar *
suet_gv_type(
	GVariant   *v
){
	return g_strdup(g_variant_get_type_string(v));
}

/**
 * suet_gv_n:
 * @v: a container
 *
 * Returns: how many children it has
 */
gint64
suet_gv_n(
	GVariant   *v
){
	return g_variant_is_container(v) ? (gint64)g_variant_n_children(v) : 0;
}

/* a "v" box opened, so the reader never sees one */
static GVariant *
unbox(
	GVariant   *c
){
	GVariant *inner;

	if (!g_variant_is_of_type(c, G_VARIANT_TYPE_VARIANT))
		return c;
	inner = g_variant_get_variant(c);
	g_variant_unref(c);
	return inner;
}

/**
 * suet_gv_child:
 * @v: a container
 * @i: a child
 *
 * Returns: (transfer full): child @i (a "v" child is opened)
 */
GVariant *
suet_gv_child(
	GVariant   *v,
	gint64      i
){
	return unbox(g_variant_get_child_value(v, (gsize)i));
}

/**
 * suet_gv_maybe:
 * @v: a maybe value
 *
 * Returns: (transfer full) (nullable): its content, %NULL for nothing
 */
GVariant *
suet_gv_maybe(
	GVariant   *v
){
	return g_variant_get_maybe(v);
}

/**
 * suet_gv_lookup:
 * @v: an "a{sv}" dictionary
 * @key: a key
 *
 * Returns: (transfer full) (nullable): the value at @key (opened)
 */
GVariant *
suet_gv_lookup(
	GVariant       *v,
	const gchar    *key
){
	return g_variant_lookup_value(v, key, NULL);
}

/**
 * suet_gv_int:
 * @v: an integer of any GVariant integer type
 *
 * Returns: its value (a "t"'s bits)
 */
gint64
suet_gv_int(
	GVariant   *v
){
	switch (g_variant_classify(v)) {
	case G_VARIANT_CLASS_BYTE:
		return g_variant_get_byte(v);
	case G_VARIANT_CLASS_INT16:
		return g_variant_get_int16(v);
	case G_VARIANT_CLASS_UINT16:
		return g_variant_get_uint16(v);
	case G_VARIANT_CLASS_INT32:
		return g_variant_get_int32(v);
	case G_VARIANT_CLASS_UINT32:
		return g_variant_get_uint32(v);
	case G_VARIANT_CLASS_INT64:
		return g_variant_get_int64(v);
	case G_VARIANT_CLASS_UINT64:
		return (gint64)g_variant_get_uint64(v);
	case G_VARIANT_CLASS_HANDLE:
		return g_variant_get_handle(v);
	default:
		return 0;
	}
}

/**
 * suet_gv_f64:
 * @v: a "d"
 *
 * Returns: its value
 */
gdouble
suet_gv_f64(
	GVariant   *v
){
	return g_variant_is_of_type(v, G_VARIANT_TYPE_DOUBLE) ? g_variant_get_double(v) : 0.0;
}

/**
 * suet_gv_bool:
 * @v: a "b"
 *
 * Returns: its value
 */
gboolean
suet_gv_bool(
	GVariant   *v
){
	return g_variant_is_of_type(v, G_VARIANT_TYPE_BOOLEAN) ? g_variant_get_boolean(v) : FALSE;
}

/**
 * suet_gv_str:
 * @v: an "s" (or "o", "g")
 *
 * Returns: (transfer full): a copy of its string
 */
gchar *
suet_gv_str(
	GVariant   *v
){
	if (!g_variant_is_of_type(v, G_VARIANT_TYPE_STRING) && !g_variant_is_of_type(v, G_VARIANT_TYPE_OBJECT_PATH) &&
	    !g_variant_is_of_type(v, G_VARIANT_TYPE_SIGNATURE))
		return g_strdup("");
	return g_strdup(g_variant_get_string(v, NULL));
}
