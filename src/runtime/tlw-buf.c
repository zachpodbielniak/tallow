/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-buf.c - the `Buf` string builder.
 */

#ifndef TALLOW_RT_COMPILATION
#define TALLOW_RT_COMPILATION
#endif
#include "tallow-rt.h"

GString *
tlw_buf_new(
	void
){
	return g_string_new(NULL);
}

void
tlw_buf_free(
	GString    *buf
){
	if (buf != NULL)
		g_string_free(buf, TRUE);
}

void
tlw_buf_push(
	GString        *buf,
	const gchar    *s
){
	g_string_append(buf, s);
}

void
tlw_buf_push_byte(
	GString    *buf,
	guint8      byte
){
	g_string_append_c(buf, (gchar)byte);
}

void
tlw_buf_push_i64(
	GString    *buf,
	gint64      v
){
	g_string_append_printf(buf, "%" G_GINT64_FORMAT, v);
}

void
tlw_buf_push_indent(
	GString    *buf,
	gint64      depth
){
	gint64 i;

	/* generated C is indented with tabs, one per level */
	for (i = 0; i < depth; i++)
		g_string_append_c(buf, '\t');
}

gint64
tlw_buf_len(
	GString    *buf
){
	return (gint64)buf->len;
}

const gchar *
tlw_buf_str(
	GString    *buf
){
	return buf->str;
}

void
tlw_buf_clear(
	GString    *buf
){
	g_string_truncate(buf, 0);
}

void
tlw_buf_truncate(
	GString    *buf,
	gint64      len
){
	if (len < 0)
		len = 0;
	if ((gsize)len < buf->len)
		g_string_truncate(buf, (gsize)len);
}

gchar *
tlw_buf_take(
	GString    *buf
){
	gchar *out;

	out = g_strndup(buf->str, buf->len);
	g_string_truncate(buf, 0);
	return out;
}
