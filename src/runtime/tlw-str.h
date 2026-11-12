/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-str.h - string helpers behind Tallow's `str` methods.
 *
 * Tallow strings are NUL-terminated UTF-8 `gchar *`. Indexes and lengths
 * are byte offsets (gint64), matching `s[i]` and `s[i..j]`. Every helper
 * returning a new string transfers ownership (`own str`).
 */

#if !defined(TALLOW_RT_INSIDE) && !defined(TALLOW_RT_COMPILATION)
#error "Only <tallow-rt.h> can be included directly."
#endif

#ifndef TLW_STR_H
#define TLW_STR_H

#include <glib.h>
#include "tlw-types.h"

G_BEGIN_DECLS

/**
 * tlw_str_len:
 * @s: a string
 *
 * Returns: the length of @s in bytes
 */
gint64
tlw_str_len(
	const gchar    *s
);

/**
 * tlw_str_at:
 * @s: a string
 * @i: byte index, bounds checked
 *
 * The check reads only the first @i + 1 bytes, so it costs O(@i), not
 * the O(n) of a strlen; `s.bytes()` gives O(1) indexing for a loop.
 * Panics when @i is negative or not below the length.
 *
 * Returns: the byte at @i (`s[i]`)
 */
guint8
tlw_str_at(
	const gchar    *s,
	gint64          i
);

/**
 * tlw_str_slice:
 * @s: a string
 * @start: first byte, clamped to [0, len]
 * @end: one past the last byte, clamped to [start, len]
 *
 * Returns: (transfer full): the bytes [@start, @end) (`s[i..j]`)
 */
gchar *
tlw_str_slice(
	const gchar    *s,
	gint64          start,
	gint64          end
);

/**
 * tlw_str_slice_from:
 * @s: a string
 * @start: first byte, clamped to [0, len]
 *
 * Returns: (transfer full): the bytes from @start to the end (`s[i..]`)
 */
gchar *
tlw_str_slice_from(
	const gchar    *s,
	gint64          start
);

/**
 * tlw_str_eq:
 * @a: (nullable): a string
 * @b: (nullable): a string
 *
 * Returns: %TRUE when both are equal (`a == b`); two %NULL are equal
 */
gboolean
tlw_str_eq(
	const gchar    *a,
	const gchar    *b
);

/**
 * tlw_str_cmp:
 * @a: (nullable): a string
 * @b: (nullable): a string
 *
 * Returns: negative, zero or positive like strcmp(); used by `<`, `>`
 */
gint
tlw_str_cmp(
	const gchar    *a,
	const gchar    *b
);

gboolean   tlw_str_starts_with(const gchar *s, const gchar *prefix);
gboolean   tlw_str_ends_with(const gchar *s, const gchar *suffix);
gboolean   tlw_str_contains(const gchar *s, const gchar *needle);
/**
 * tlw_str_find: (skip)
 *
 * Returns a scalar optional; for generated code, not introspection.
 */
TlwOptI64  tlw_str_find(const gchar *s, const gchar *needle);
/**
 * tlw_str_rfind: (skip)
 *
 * Returns a scalar optional; for generated code, not introspection.
 */
TlwOptI64  tlw_str_rfind(const gchar *s, const gchar *needle);
/**
 * tlw_str_find_byte: (skip)
 *
 * Returns a scalar optional; for generated code, not introspection.
 */
TlwOptI64  tlw_str_find_byte(const gchar *s, guint8 byte);
/**
 * tlw_str_rfind_byte: (skip)
 *
 * Returns a scalar optional; for generated code, not introspection.
 */
TlwOptI64  tlw_str_rfind_byte(const gchar *s, guint8 byte);
gchar     *tlw_str_dup(const gchar *s);
gchar     *tlw_str_from_byte(guint8 byte);
gchar     *tlw_str_from_i64(gint64 v);
/**
 * tlw_str_parse_i64: (skip)
 *
 * Returns a scalar optional; for generated code, not introspection.
 */
TlwOptI64  tlw_str_parse_i64(const gchar *s);
/**
 * tlw_str_parse_f64: (skip)
 *
 * Returns a scalar optional; for generated code, not introspection.
 */
TlwOptF64  tlw_str_parse_f64(const gchar *s);
gchar     *tlw_str_trim(const gchar *s);
gchar     *tlw_str_trim_start(const gchar *s);
gchar     *tlw_str_upper(const gchar *s);
gchar     *tlw_str_lower(const gchar *s);
gchar     *tlw_str_replace(const gchar *s, const gchar *from, const gchar *to);
gchar     *tlw_str_repeat(const gchar *s, gint64 n);
gchar     *tlw_str_strip_prefix(const gchar *s, const gchar *prefix);
gchar     *tlw_str_strip_suffix(const gchar *s, const gchar *suffix);
gchar     *tlw_str_basename(const gchar *path);
gchar     *tlw_str_dirname(const gchar *path);
gchar     *tlw_str_path_join(const gchar *a, const gchar *b);
gchar     *tlw_str_c_escape(const gchar *s);
gchar     *tlw_str_dedent(const gchar *s);

/**
 * tlw_str_bytes:
 * @s: a string
 *
 * The bytes of @s (without the terminating NUL) as an array, for O(1)
 * indexing in byte-oriented code such as lexers.
 *
 * Returns: (transfer full) (element-type guint8): a #GArray of bytes
 */
GArray *
tlw_str_bytes(
	const gchar    *s
);

/**
 * tlw_bytes_slice:
 * @bytes: (element-type guint8): a byte array
 * @start: first byte, clamped to [0, len]
 * @end: one past the last byte, clamped to [start, len]
 *
 * Returns: (transfer full): the bytes [@start, @end) as a string
 */
gchar *
tlw_bytes_slice(
	GArray     *bytes,
	gint64      start,
	gint64      end
);

/**
 * tlw_str_from_f64:
 * @v: a double
 *
 * Shortest text that reads back as @v; always contains a '.', 'e',
 * "inf" or "nan" so it is a valid C floating literal.
 *
 * Returns: (transfer full): the text
 */
gchar *
tlw_str_from_f64(
	gdouble     v
);

/**
 * tlw_str_parse_u64_radix: (skip)
 * @s: digits, without prefix
 * @radix: 2 to 36
 *
 * Returns: the value, or none when @s is empty, has a bad digit or overflows
 */
TlwOptU64
tlw_str_parse_u64_radix(
	const gchar    *s,
	gint64          radix
);

/**
 * tlw_str_split:
 * @s: a string
 * @sep: separator; empty splits into single bytes
 *
 * Returns: (transfer full) (element-type utf8): the pieces, owning
 */
GPtrArray *
tlw_str_split(
	const gchar    *s,
	const gchar    *sep
);

/**
 * tlw_str_lines:
 * @s: a string
 *
 * Splits on "\n", dropping one trailing empty line.
 *
 * Returns: (transfer full) (element-type utf8): the lines, owning
 */
GPtrArray *
tlw_str_lines(
	const gchar    *s
);

/**
 * tlw_str_join:
 * @parts: (element-type utf8): strings
 * @sep: separator
 *
 * Returns: (transfer full): @parts joined with @sep
 */
gchar *
tlw_str_join(
	GPtrArray      *parts,
	const gchar    *sep
);

/**
 * tlw_str_array_sort:
 * @parts: (element-type utf8): strings to sort in place, bytewise
 */
void
tlw_str_array_sort(
	GPtrArray      *parts
);

G_END_DECLS

#endif /* TLW_STR_H */
