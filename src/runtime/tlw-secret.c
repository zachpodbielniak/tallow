/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-secret.c - owned memory that is wiped before it is freed.
 */

#ifndef TALLOW_RT_COMPILATION
#define TALLOW_RT_COMPILATION
#endif

#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif

#include "tlw-compat.h"
#include <string.h>
#include "tallow-rt.h"

void
tlw_secret_wipe(
	gchar          *s
){
	if (s != NULL)
		explicit_bzero(s, strlen(s));
}

void
tlw_secret_free(
	gchar          *s
){
	tlw_secret_wipe(s);
	g_free(s);
}

void
tlw_secret_cleanup(
	gchar         **s
){
	tlw_secret_free(*s);
}

void
tlw_secret_bytes_wipe(
	GArray         *a
){
	if (a != NULL && a->len > 0)
		explicit_bzero(a->data, (gsize)a->len * g_array_get_element_size(a));
}

void
tlw_secret_bytes_free(
	GArray         *a
){
	if (a == NULL)
		return;
	tlw_secret_bytes_wipe(a);
	g_array_unref(a);
}

void
tlw_secret_bytes_cleanup(
	GArray        **a
){
	tlw_secret_bytes_free(*a);
}

gboolean
tlw_constant_time_eq(
	GArray         *a,
	GArray         *b
){
	/* volatile: every byte is read and every difference kept, whatever the
	 * optimizer could work out about the result */
	const volatile guint8 *x = (const volatile guint8 *)a->data;
	const volatile guint8 *y = (const volatile guint8 *)b->data;
	volatile guint8 diff = 0;
	guint i;

	if (a->len != b->len)
		return FALSE;
	for (i = 0; i < a->len; i++)
		diff |= x[i] ^ y[i];
	return diff == 0;
}
