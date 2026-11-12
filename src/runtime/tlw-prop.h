/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-prop.h - property tests (tallow 0.15).
 *
 * `prop "title" (a: i64, xs: [i64]) { assert(...); }` is a fallible
 * function of its parameters; under `tallow test` the generated test case
 * hands tlw_prop_run() a description of each parameter (a TlwPropSpec) and
 * a thunk that unpacks generated values into a call. The runner draws
 * random values, growing in size, until the property fails or the runs
 * are used up; a failure is shrunk greedily towards small values and
 * reported with the seed that reproduces it.
 *
 * Environment: TLW_PROP_RUNS (default 100), TLW_PROP_SEED (default random).
 */

#if !defined(TALLOW_RT_INSIDE) && !defined(TALLOW_RT_COMPILATION)
#error "Only <tallow-rt.h> can be included directly."
#endif

#ifndef TLW_PROP_H
#define TLW_PROP_H

#include <glib.h>

G_BEGIN_DECLS

/**
 * TlwPropKind:
 * @TLW_PROP_INT: an integer between the spec's bounds (`i8` .. `u32`, `i64`)
 * @TLW_PROP_U64: a `u64`
 * @TLW_PROP_BOOL: a `bool`
 * @TLW_PROP_F64: an `f64` (or `f32`)
 * @TLW_PROP_STR: a `str` (printable ASCII)
 * @TLW_PROP_ARR_INT: an `[i64]`
 * @TLW_PROP_ARR_STR: a `[str]`
 *
 * The kinds of value a property parameter can take.
 */
typedef enum {
	TLW_PROP_INT,
	TLW_PROP_U64,
	TLW_PROP_BOOL,
	TLW_PROP_F64,
	TLW_PROP_STR,
	TLW_PROP_ARR_INT,
	TLW_PROP_ARR_STR
} TlwPropKind;

/**
 * TlwPropSpec:
 * @kind: what to generate
 * @lo: the smallest integer (TLW_PROP_INT)
 * @hi: the largest integer (TLW_PROP_INT)
 * @name: the parameter's name, for the report
 *
 * One parameter of a property.
 */
typedef struct {
	TlwPropKind     kind;
	gint64          lo;
	gint64          hi;
	const gchar    *name;
} TlwPropSpec;

/**
 * TlwPropVal:
 * @i: an integer or bool (TLW_PROP_INT, TLW_PROP_BOOL)
 * @u: a u64 (TLW_PROP_U64)
 * @f: a double (TLW_PROP_F64)
 * @s: a string (TLW_PROP_STR), owned by the runner
 * @a: a GArray of gint64 (TLW_PROP_ARR_INT) or a GPtrArray of strings
 *   (TLW_PROP_ARR_STR), owned by the runner
 *
 * One generated value; the thunk borrows it for the call.
 */
typedef struct {
	gint64      i;
	guint64     u;
	gdouble     f;
	gchar      *s;
	gpointer    a;
} TlwPropVal;

/**
 * TlwPropThunk:
 * @args: one value per parameter, in order
 * @error: where the property's failure goes
 *
 * Calls the property with @args converted to its parameter types.
 *
 * Returns: %TRUE when the property holds for @args
 */
typedef gboolean (*TlwPropThunk)(const TlwPropVal *args, GError **error);

/**
 * tlw_prop_run:
 * @title: the property's title
 * @specs: (array length=n): one spec per parameter
 * @n: the number of parameters
 * @thunk: (scope call): calls the property
 * @error: the shrunk counterexample, when the property fails
 *
 * Runs the property against generated values.
 *
 * Returns: %TRUE when every run held
 */
gboolean
tlw_prop_run(
	const gchar          *title,
	const TlwPropSpec    *specs,
	guint                 n,
	TlwPropThunk          thunk,
	GError              **error
);

G_END_DECLS

#endif /* TLW_PROP_H */
