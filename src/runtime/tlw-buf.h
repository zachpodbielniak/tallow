/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-buf.h - the `Buf` string builder (a GString underneath).
 */

#if !defined(TALLOW_RT_INSIDE) && !defined(TALLOW_RT_COMPILATION)
#error "Only <tallow-rt.h> can be included directly."
#endif

#ifndef TLW_BUF_H
#define TLW_BUF_H

#include <glib.h>

G_BEGIN_DECLS

/**
 * tlw_buf_new:
 *
 * Returns: (transfer full): an empty string builder
 */
GString *
tlw_buf_new(
	void
);

/**
 * tlw_buf_free:
 * @buf: (transfer full) (nullable): a builder
 *
 * Frees @buf and its contents. Accepts %NULL.
 */
void
tlw_buf_free(
	GString    *buf
);

void         tlw_buf_push(GString *buf, const gchar *s);
void         tlw_buf_push_byte(GString *buf, guint8 byte);
void         tlw_buf_push_i64(GString *buf, gint64 v);
void         tlw_buf_push_indent(GString *buf, gint64 depth);
gint64       tlw_buf_len(GString *buf);
const gchar *tlw_buf_str(GString *buf);
void         tlw_buf_clear(GString *buf);
void         tlw_buf_truncate(GString *buf, gint64 len);

/**
 * tlw_buf_take:
 * @buf: a builder
 *
 * Moves the contents out and leaves @buf empty and reusable.
 *
 * Returns: (transfer full): the accumulated string
 */
gchar *
tlw_buf_take(
	GString    *buf
);

G_END_DECLS

#endif /* TLW_BUF_H */
