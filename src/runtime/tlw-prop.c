/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-prop.c - the property test runner (tallow 0.15).
 *
 * Generation: run k of N draws values of size k (integers in [-k, k],
 * strings and arrays up to k long), with an occasional edge value (the
 * type's bounds, 0, 1, -1). Shrinking: while some candidate of some
 * parameter still fails the property, keep the first such candidate.
 * Every candidate is strictly smaller than the value it replaces (closer
 * to 0, shorter, fewer elements), so shrinking ends.
 */

#ifndef TALLOW_RT_COMPILATION
#define TALLOW_RT_COMPILATION
#endif
#include "tallow-rt.h"

#include <string.h>
#include <math.h>

/* give up shrinking after this many successful steps */
#define TLW_PROP_MAX_SHRINKS (1000)

/* ---- values ---- */

static void
val_clear(
	const TlwPropSpec    *spec,
	TlwPropVal           *v
){
	g_clear_pointer(&v->s, g_free);
	if (v->a != NULL) {
		if (spec->kind == TLW_PROP_ARR_INT)
			g_array_unref((GArray *)v->a);
		else
			g_ptr_array_unref((GPtrArray *)v->a);
		v->a = NULL;
	}
}

static GArray *
arr_int_new(
	void
){
	return g_array_new(FALSE, TRUE, sizeof(gint64));
}

static GPtrArray *
arr_str_new(
	void
){
	return g_ptr_array_new_with_free_func(g_free);
}

/* ---- generation ---- */

/* an integer of size `size` inside [lo, hi], sometimes an edge value */
static gint64
gen_int(
	GRand     *rng,
	gint64     lo,
	gint64     hi,
	guint      size
){
	gint64 v;
	gint64 edges[5];

	if (g_rand_int_range(rng, 0, 10) == 0) {
		edges[0] = lo;
		edges[1] = hi;
		edges[2] = 0;
		edges[3] = 1;
		edges[4] = -1;
		v = edges[g_rand_int_range(rng, 0, 5)];
	} else {
		v = (gint64)g_rand_int_range(rng, -(gint32)size, (gint32)size + 1);
	}
	if (v < lo)
		v = lo;
	if (v > hi)
		v = hi;
	return v;
}

static gchar *
gen_str(
	GRand    *rng,
	guint     size
){
	GString *s;
	guint len;
	guint i;

	len = (guint)g_rand_int_range(rng, 0, (gint32)size + 1);
	s = g_string_sized_new(len);
	/* printable ASCII: space .. tilde */
	for (i = 0; i < len; i++)
		g_string_append_c(s, (gchar)g_rand_int_range(rng, 32, 127));
	return g_string_free(s, FALSE);
}

static TlwPropVal
gen(
	GRand                *rng,
	const TlwPropSpec    *spec,
	guint                 size
){
	TlwPropVal v;
	guint len;
	guint i;

	memset(&v, 0, sizeof(v));
	switch (spec->kind) {
	case TLW_PROP_INT:
		v.i = gen_int(rng, spec->lo, spec->hi, size);
		break;
	case TLW_PROP_U64:
		if (g_rand_int_range(rng, 0, 10) == 0)
			v.u = g_rand_boolean(rng) ? G_MAXUINT64 : 0;
		else
			v.u = (guint64)g_rand_int_range(rng, 0, (gint32)size + 1);
		break;
	case TLW_PROP_BOOL:
		v.i = g_rand_boolean(rng) ? 1 : 0;
		break;
	case TLW_PROP_F64:
		if (g_rand_int_range(rng, 0, 10) == 0)
			v.f = 0.0;
		else
			v.f = g_rand_double_range(rng, -(gdouble)size - 1.0, (gdouble)size + 1.0);
		break;
	case TLW_PROP_STR:
		v.s = gen_str(rng, size);
		break;
	case TLW_PROP_ARR_INT:
		v.a = arr_int_new();
		len = (guint)g_rand_int_range(rng, 0, (gint32)(size / 2) + 2);
		for (i = 0; i < len; i++) {
			gint64 x = gen_int(rng, G_MININT64, G_MAXINT64, size);

			g_array_append_val((GArray *)v.a, x);
		}
		break;
	case TLW_PROP_ARR_STR:
		v.a = arr_str_new();
		len = (guint)g_rand_int_range(rng, 0, (gint32)(size / 2) + 2);
		for (i = 0; i < len; i++)
			g_ptr_array_add((GPtrArray *)v.a, gen_str(rng, size / 2 + 1));
		break;
	}
	return v;
}

/* ---- shrinking ---- */

/* integer candidates strictly closer to 0 (or to lo when 0 is outside) */
static void
shrink_int(
	gint64     v,
	gint64     lo,
	gint64     hi,
	GArray    *out
){
	gint64 target;
	gint64 c;

	target = 0;
	if (lo > 0)
		target = lo;
	if (hi < 0)
		target = hi;
	if (v == target)
		return;
	g_array_append_val(out, target);
	/* halfway, then one step */
	c = target + (v - target) / 2;
	if (c != target && c != v)
		g_array_append_val(out, c);
	c = v > target ? v - 1 : v + 1;
	if (c != target)
		g_array_append_val(out, c);
}

/* every candidate for v, appended to `out` (each a fresh value) */
static void
shrink(
	const TlwPropSpec    *spec,
	const TlwPropVal     *v,
	GArray               *out
){
	TlwPropVal c;
	guint i;
	guint n;

	switch (spec->kind) {
	case TLW_PROP_INT: {
		g_autoptr(GArray) xs = g_array_new(FALSE, FALSE, sizeof(gint64));

		shrink_int(v->i, spec->lo, spec->hi, xs);
		for (i = 0; i < xs->len; i++) {
			memset(&c, 0, sizeof(c));
			c.i = g_array_index(xs, gint64, i);
			g_array_append_val(out, c);
		}
		break;
	}
	case TLW_PROP_U64:
		if (v->u == 0)
			break;
		memset(&c, 0, sizeof(c));
		g_array_append_val(out, c);
		if (v->u / 2 != 0) {
			c.u = v->u / 2;
			g_array_append_val(out, c);
		}
		c.u = v->u - 1;
		if (c.u != 0 && c.u != v->u / 2)
			g_array_append_val(out, c);
		break;
	case TLW_PROP_BOOL:
		if (v->i != 0) {
			memset(&c, 0, sizeof(c));
			g_array_append_val(out, c);
		}
		break;
	case TLW_PROP_F64:
		memset(&c, 0, sizeof(c));
		if (v->f != 0.0) {
			g_array_append_val(out, c);
			c.f = trunc(v->f);
			if (c.f != v->f && c.f != 0.0)
				g_array_append_val(out, c);
			c.f = v->f / 2.0;
			if (fabs(v->f) > 1e-6)
				g_array_append_val(out, c);
		}
		break;
	case TLW_PROP_STR:
		n = (guint)strlen(v->s);
		if (n == 0)
			break;
		memset(&c, 0, sizeof(c));
		c.s = g_strdup("");
		g_array_append_val(out, c);
		if (n > 1) {
			c.s = g_strndup(v->s, n / 2);
			g_array_append_val(out, c);
			c.s = g_strdup(v->s + n / 2);
			g_array_append_val(out, c);
		}
		/* simplify one character at a time to 'a' (the first 32) */
		for (i = 0; i < n && i < 32; i++) {
			if (v->s[i] == 'a')
				continue;
			c.s = g_strdup(v->s);
			c.s[i] = 'a';
			g_array_append_val(out, c);
		}
		/* drop one character at a time (the first 32) */
		for (i = 0; i < n && i < 32; i++) {
			GString *t = g_string_new(v->s);

			g_string_erase(t, (gssize)i, 1);
			c.s = g_string_free(t, FALSE);
			g_array_append_val(out, c);
		}
		break;
	case TLW_PROP_ARR_INT: {
		GArray *src = v->a;

		if (src->len == 0)
			break;
		memset(&c, 0, sizeof(c));
		c.a = arr_int_new();
		g_array_append_val(out, c);
		/* halves, then each element dropped, then each element smaller */
		if (src->len > 1) {
			c.a = arr_int_new();
			g_array_append_vals(c.a, src->data, src->len / 2);
			g_array_append_val(out, c);
			c.a = arr_int_new();
			g_array_append_vals(c.a, &g_array_index(src, gint64, src->len / 2), src->len - src->len / 2);
			g_array_append_val(out, c);
		}
		for (i = 0; i < src->len && i < 32; i++) {
			c.a = arr_int_new();
			g_array_append_vals(c.a, src->data, src->len);
			g_array_remove_index(c.a, i);
			g_array_append_val(out, c);
		}
		for (i = 0; i < src->len && i < 32; i++) {
			g_autoptr(GArray) xs = g_array_new(FALSE, FALSE, sizeof(gint64));
			guint k;

			shrink_int(g_array_index(src, gint64, i), G_MININT64, G_MAXINT64, xs);
			for (k = 0; k < xs->len; k++) {
				c.a = arr_int_new();
				g_array_append_vals(c.a, src->data, src->len);
				g_array_index((GArray *)c.a, gint64, i) = g_array_index(xs, gint64, k);
				g_array_append_val(out, c);
			}
		}
		break;
	}
	case TLW_PROP_ARR_STR: {
		GPtrArray *src = v->a;
		guint k;

		if (src->len == 0)
			break;
		memset(&c, 0, sizeof(c));
		c.a = arr_str_new();
		g_array_append_val(out, c);
		for (i = 0; i < src->len && i < 32; i++) {
			c.a = arr_str_new();
			for (k = 0; k < src->len; k++)
				if (k != i)
					g_ptr_array_add(c.a, g_strdup(g_ptr_array_index(src, k)));
			g_array_append_val(out, c);
		}
		for (i = 0; i < src->len && i < 32; i++) {
			const gchar *e = g_ptr_array_index(src, i);

			if (e[0] == '\0')
				continue;
			c.a = arr_str_new();
			for (k = 0; k < src->len; k++)
				g_ptr_array_add(c.a, g_strdup(k == i ? "" : (const gchar *)g_ptr_array_index(src, k)));
			g_array_append_val(out, c);
		}
		break;
	}
	}
}

/* ---- reporting ---- */

static void
show(
	GString              *out,
	const TlwPropSpec    *spec,
	const TlwPropVal     *v
){
	guint i;

	switch (spec->kind) {
	case TLW_PROP_INT:
		g_string_append_printf(out, "%" G_GINT64_FORMAT, v->i);
		break;
	case TLW_PROP_U64:
		g_string_append_printf(out, "%" G_GUINT64_FORMAT, v->u);
		break;
	case TLW_PROP_BOOL:
		g_string_append(out, v->i != 0 ? "true" : "false");
		break;
	case TLW_PROP_F64:
		g_string_append_printf(out, "%.17g", v->f);
		break;
	case TLW_PROP_STR: {
		g_autofree gchar *e = g_strescape(v->s, NULL);

		g_string_append_printf(out, "\"%s\"", e);
		break;
	}
	case TLW_PROP_ARR_INT: {
		GArray *a = v->a;

		g_string_append_c(out, '[');
		for (i = 0; i < a->len; i++)
			g_string_append_printf(out, "%s%" G_GINT64_FORMAT, i > 0 ? ", " : "", g_array_index(a, gint64, i));
		g_string_append_c(out, ']');
		break;
	}
	case TLW_PROP_ARR_STR: {
		GPtrArray *a = v->a;

		g_string_append_c(out, '[');
		for (i = 0; i < a->len; i++) {
			g_autofree gchar *e = g_strescape(g_ptr_array_index(a, i), NULL);

			g_string_append_printf(out, "%s\"%s\"", i > 0 ? ", " : "", e);
		}
		g_string_append_c(out, ']');
		break;
	}
	}
}

/* call the property; on failure keep its error in *last */
static gboolean
holds(
	TlwPropThunk         thunk,
	const TlwPropVal    *vals,
	GError             **last
){
	GError *err = NULL;

	if (thunk(vals, &err))
		return TRUE;
	g_clear_error(last);
	*last = err != NULL ? err : g_error_new_literal(TLW_ERROR, TLW_ERROR_TEST, "the property failed");
	return FALSE;
}

/* an environment number, or `dflt` */
static guint64
env_num(
	const gchar    *name,
	guint64         dflt
){
	const gchar *s;
	guint64 v;

	s = g_getenv(name);
	if (s == NULL || !g_ascii_string_to_unsigned(s, 10, 0, G_MAXUINT32, &v, NULL))
		return dflt;
	return v;
}

gboolean
tlw_prop_run(
	const gchar          *title,
	const TlwPropSpec    *specs,
	guint                 n,
	TlwPropThunk          thunk,
	GError              **error
){
	g_autoptr(GRand) rng = NULL;
	g_autofree TlwPropVal *vals = NULL;
	g_autoptr(GError) last = NULL;
	guint64 runs;
	guint32 seed;
	guint run;
	guint i;

	runs = env_num("TLW_PROP_RUNS", 100);
	seed = (guint32)env_num("TLW_PROP_SEED", g_random_int());
	rng = g_rand_new_with_seed(seed);
	vals = g_new0(TlwPropVal, n > 0 ? n : 1);
	for (run = 0; run < runs; run++) {
		gboolean failed;

		for (i = 0; i < n; i++)
			vals[i] = gen(rng, &specs[i], run);
		failed = !holds(thunk, vals, &last);
		if (failed) {
			GString *msg;
			guint steps;
			gboolean changed;

			/* shrink: keep the first candidate that still fails */
			steps = 0;
			changed = TRUE;
			while (changed && steps < TLW_PROP_MAX_SHRINKS) {
				changed = FALSE;
				for (i = 0; i < n && !changed; i++) {
					g_autoptr(GArray) cands = g_array_new(FALSE, FALSE, sizeof(TlwPropVal));
					guint k;

					shrink(&specs[i], &vals[i], cands);
					for (k = 0; k < cands->len; k++) {
						TlwPropVal saved = vals[i];
						TlwPropVal *cand = &g_array_index(cands, TlwPropVal, k);

						if (changed) {
							val_clear(&specs[i], cand);
							continue;
						}
						vals[i] = *cand;
						if (!holds(thunk, vals, &last)) {
							val_clear(&specs[i], &saved);
							changed = TRUE;
							steps++;
						} else {
							vals[i] = saved;
							val_clear(&specs[i], cand);
						}
					}
				}
			}
			msg = g_string_new(NULL);
			g_string_append_printf(msg, "property \"%s\" falsified after %u run%s (TLW_PROP_SEED=%u):", title,
				run + 1, run == 0 ? "" : "s", seed);
			for (i = 0; i < n; i++) {
				g_string_append_printf(msg, "%s %s = ", i == 0 ? "" : ",", specs[i].name);
				show(msg, &specs[i], &vals[i]);
			}
			g_string_append_printf(msg, "\n%s", last->message);
			g_set_error_literal(error, TLW_ERROR, TLW_ERROR_TEST, msg->str);
			g_string_free(msg, TRUE);
			for (i = 0; i < n; i++)
				val_clear(&specs[i], &vals[i]);
			return FALSE;
		}
		for (i = 0; i < n; i++)
			val_clear(&specs[i], &vals[i]);
	}
	return TRUE;
}
