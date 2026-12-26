/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-core.c - error domain, aborts, bounds checks, boxing and argv glue.
 */

#ifndef TALLOW_RT_COMPILATION
#define TALLOW_RT_COMPILATION
#endif
#include "tallow-rt.h"

#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>

G_DEFINE_QUARK(tallow-error-quark, tlw_error)

void
tlw_unreachable(
	void
){
	tlw_panic("reached code the compiler proved unreachable");
}

/* this thread's panic handler (0.42.0); NULL: abort */
static __thread TlwPanicHandler tlw_panic_handler = NULL;
static __thread gpointer tlw_panic_handler_data = NULL;

void
tlw_panic_set_handler(
	TlwPanicHandler    handler,
	gpointer           user_data
){
	tlw_panic_handler = handler;
	tlw_panic_handler_data = handler != NULL ? user_data : NULL;
}

TlwPanicHandler
tlw_panic_get_handler(
	gpointer    *user_data
){
	if (user_data != NULL)
		*user_data = tlw_panic_handler_data;
	return tlw_panic_handler;
}

void
tlw_panic(
	const gchar    *message
){
	TlwPanicHandler handler;

	/* cleared first, so a panic inside the handler aborts instead of
	 * recursing; a handler that returns falls through to the abort */
	handler = tlw_panic_handler;
	if (handler != NULL) {
		gpointer data;

		data = tlw_panic_handler_data;
		tlw_panic_handler = NULL;
		tlw_panic_handler_data = NULL;
		handler(message, data);
	}
	fflush(stdout);
	fprintf(stderr, "tallow: panic: %s\n", message != NULL ? message : "(null)");
	fflush(stderr);
	abort();
}

guint
tlw_index(
	gint64      index,
	guint       len
){
	gchar buf[96];

	/* negative or past-the-end: a programming error, not a GError */
	if (index < 0 || (guint64)index >= (guint64)len) {
		g_snprintf(buf, sizeof(buf), "index %" G_GINT64_FORMAT " out of range (length %u)",
			index, len);
		tlw_panic(buf);
	}
	return (guint)index;
}

gpointer
tlw_replace_ptr(
	gpointer    slot,
	gpointer    value
){
	gpointer *p;
	gpointer old;

	/* the old value moves to the caller; the slot takes the new one */
	p = (gpointer *)slot;
	old = *p;
	*p = value;
	return old;
}

void
tlw_exit(
	gint64      code
){
	fflush(stdout);
	fflush(stderr);
	exit((int)code);
}

const gchar *
tlw_bool_str(
	gboolean    value
){
	return value ? "true" : "false";
}

GPtrArray *
tlw_args_new(
	gint        argc,
	gchar     **argv
){
	GPtrArray *args;
	gint i;

	/* borrowed strings: no element free function */
	args = g_ptr_array_sized_new((guint)argc + 1);
	for (i = 0; i < argc; i++)
		g_ptr_array_add(args, argv[i]);
	/* keep a NULL terminator past the end so tlw_args_argv() can hand
	 * the vector straight to C APIs expecting argv */
	g_ptr_array_add(args, NULL);
	g_ptr_array_set_size(args, (guint)argc);
	return args;
}

gchar **
tlw_args_argv(
	GPtrArray  *args,
	gint       *out_argc
){
	if (out_argc != NULL)
		*out_argc = (gint)args->len;
	return (gchar **)args->pdata;
}

gpointer
tlw_box_i64(
	gint64      v
){
	gint64 *p;

	p = g_new(gint64, 1);
	*p = v;
	return p;
}

gpointer
tlw_box_u64(
	guint64     v
){
	guint64 *p;

	p = g_new(guint64, 1);
	*p = v;
	return p;
}

gpointer
tlw_box_f64(
	gdouble     v
){
	gdouble *p;

	p = g_new(gdouble, 1);
	*p = v;
	return p;
}

gpointer
tlw_box_int(
	gint        v
){
	gint *p;

	p = g_new(gint, 1);
	*p = v;
	return p;
}

gpointer
tlw_box_bool(
	gboolean    v
){
	gboolean *p;

	p = g_new(gboolean, 1);
	*p = v;
	return p;
}

guint
tlw_i64_hash(
	gconstpointer   key
){
	return g_int64_hash(key);
}

gboolean
tlw_i64_equal(
	gconstpointer   a,
	gconstpointer   b
){
	return g_int64_equal(a, b);
}

gpointer
tlw_unwrap(
	gconstpointer   p
){
	if (p == NULL)
		tlw_panic("unwrap of none");
	return (gpointer)p;
}

gpointer
tlw_expect(
	gconstpointer   p,
	const gchar    *why
){
	if (p == NULL) {
		g_autofree gchar *msg = g_strconcat("none, but expected: ", why, NULL);

		tlw_panic(msg);
	}
	return (gpointer)p;
}

void
tlw_report_error(
	const gchar    *prog,
	const GError   *error
){
	g_autofree gchar *base = NULL;

	base = g_path_get_basename(prog != NULL ? prog : "tallow");
	fflush(stdout);
	fprintf(stderr, "%s: error: %s\n", base, error != NULL ? error->message : "unknown error");
}

/* this thread's contract-violation handler (0.35.4); NULL: abort */
static __thread TlwContractHandler tlw_contract_handler = NULL;
static __thread gpointer tlw_contract_handler_data = NULL;

void
tlw_contract_set_handler(
	TlwContractHandler    handler,
	gpointer              user_data
){
	tlw_contract_handler = handler;
	tlw_contract_handler_data = handler != NULL ? user_data : NULL;
}

TlwContractHandler
tlw_contract_get_handler(
	gpointer    *user_data
){
	if (user_data != NULL)
		*user_data = tlw_contract_handler_data;
	return tlw_contract_handler;
}

void
tlw_contract_failed(
	const gchar    *kind,
	const gchar    *where,
	const gchar    *text
){
	TlwContractHandler handler;

	/* a host's handler leaves with a longjmp (or exits); one that returns
	 * falls through to the default. It is cleared first so a violation
	 * inside the handler aborts instead of recursing */
	handler = tlw_contract_handler;
	if (handler != NULL) {
		gpointer data;

		data = tlw_contract_handler_data;
		tlw_contract_handler = NULL;
		tlw_contract_handler_data = NULL;
		handler(kind, where, text, data);
	}
	/* like tlw_panic: flush what the program printed, then abort */
	fflush(stdout);
	fprintf(stderr, "tallow: contract violated: %s %s (%s)\n", kind, text, where);
	fflush(stderr);
	abort();
}

void
tlw_fuzz_alarm(
	gint64    secs
){
	/* a negative or huge value would wrap: clamp to what alarm() takes */
	if (secs < 0)
		secs = 0;
	if (secs > (gint64)G_MAXUINT)
		secs = (gint64)G_MAXUINT;
	(void)alarm((unsigned int)secs);
}

/* how many contract clauses this thread is evaluating (0 or 1) */
static __thread guint tlw_contract_depth = 0;

gboolean
tlw_contract_begin(
	void
){
	/* a clause evaluated inside another clause is not checked: contract
	 * evaluation does not re-check contracts (Eiffel's rule), so a clause
	 * that calls its own function terminates */
	if (tlw_contract_depth > 0)
		return FALSE;
	tlw_contract_depth++;
	return TRUE;
}

gboolean
tlw_contract_end(
	gboolean    ok
){
	/* the clause is evaluated: checks are on again */
	tlw_contract_depth--;
	return ok;
}
