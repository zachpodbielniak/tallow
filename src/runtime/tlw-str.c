/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-str.c - string helpers behind Tallow's `str` methods.
 */

#ifndef TALLOW_RT_COMPILATION
#define TALLOW_RT_COMPILATION
#endif
#include "tallow-rt.h"

#include <string.h>
#include <stdlib.h>
#include <errno.h>

gint64
tlw_str_len(
	const gchar    *s
){
	return (gint64)strlen(s);
}

/*
 * tlw_str_at:
 * The string has no stored length, so the bounds check scans only the
 * first i + 1 bytes (strnlen stops at the terminator): O(i), not O(n).
 * The full length is measured only on the way to the out-of-range panic,
 * whose message names it.
 */
guint8
tlw_str_at(
	const gchar    *s,
	gint64          i
){
	if (i >= 0 && strnlen(s, (gsize)i + 1) > (gsize)i)
		return (guint8)s[i];
	return (guint8)s[tlw_index(i, (guint)strlen(s))];
}

/*
 * clamp_range:
 * Clamp [start, end) into [0, len] with start <= end, so slicing never
 * reads out of bounds and an inverted range yields "".
 */
static void
clamp_range(
	gint64      len,
	gint64     *start,
	gint64     *end
){
	if (*start < 0)
		*start = 0;
	if (*start > len)
		*start = len;
	if (*end > len)
		*end = len;
	if (*end < *start)
		*end = *start;
}

gchar *
tlw_str_slice(
	const gchar    *s,
	gint64          start,
	gint64          end
){
	clamp_range((gint64)strlen(s), &start, &end);
	return g_strndup(s + start, (gsize)(end - start));
}

gchar *
tlw_str_slice_from(
	const gchar    *s,
	gint64          start
){
	return tlw_str_slice(s, start, (gint64)strlen(s));
}

gboolean
tlw_str_eq(
	const gchar    *a,
	const gchar    *b
){
	return g_strcmp0(a, b) == 0;
}

gint
tlw_str_cmp(
	const gchar    *a,
	const gchar    *b
){
	return g_strcmp0(a, b);
}

gboolean
tlw_str_starts_with(
	const gchar    *s,
	const gchar    *prefix
){
	return g_str_has_prefix(s, prefix);
}

gboolean
tlw_str_ends_with(
	const gchar    *s,
	const gchar    *suffix
){
	return g_str_has_suffix(s, suffix);
}

gboolean
tlw_str_contains(
	const gchar    *s,
	const gchar    *needle
){
	return strstr(s, needle) != NULL;
}

TlwOptI64
tlw_str_find(
	const gchar    *s,
	const gchar    *needle
){
	const gchar *p;

	p = strstr(s, needle);
	if (p == NULL)
		return tlw_opt_i64_none();
	return tlw_opt_i64_some((gint64)(p - s));
}

TlwOptI64
tlw_str_rfind(
	const gchar    *s,
	const gchar    *needle
){
	const gchar *p;

	p = g_strrstr(s, needle);
	if (p == NULL)
		return tlw_opt_i64_none();
	return tlw_opt_i64_some((gint64)(p - s));
}

TlwOptI64
tlw_str_find_byte(
	const gchar    *s,
	guint8          byte
){
	const gchar *p;

	p = strchr(s, (int)byte);
	if (p == NULL || byte == 0)
		return tlw_opt_i64_none();
	return tlw_opt_i64_some((gint64)(p - s));
}

TlwOptI64
tlw_str_rfind_byte(
	const gchar    *s,
	guint8          byte
){
	const gchar *p;

	p = strrchr(s, (int)byte);
	if (p == NULL || byte == 0)
		return tlw_opt_i64_none();
	return tlw_opt_i64_some((gint64)(p - s));
}

gchar *
tlw_str_dup(
	const gchar    *s
){
	return g_strdup(s);
}

gchar *
tlw_str_from_byte(
	guint8      byte
){
	gchar *s;

	s = g_new(gchar, 2);
	s[0] = (gchar)byte;
	s[1] = '\0';
	return s;
}

gchar *
tlw_str_from_i64(
	gint64      v
){
	return g_strdup_printf("%" G_GINT64_FORMAT, v);
}

TlwOptI64
tlw_str_parse_i64(
	const gchar    *s
){
	gint64 v;
	gchar *end;

	/* the whole string must be a decimal integer (optionally signed) */
	if (s == NULL || *s == '\0')
		return tlw_opt_i64_none();
	errno = 0;
	v = g_ascii_strtoll(s, &end, 10);
	if (errno != 0 || *end != '\0')
		return tlw_opt_i64_none();
	return tlw_opt_i64_some(v);
}

TlwOptF64
tlw_str_parse_f64(
	const gchar    *s
){
	gdouble v;
	gchar *end;

	if (s == NULL || *s == '\0')
		return tlw_opt_f64_none();
	errno = 0;
	v = g_ascii_strtod(s, &end);
	if (errno != 0 || *end != '\0')
		return tlw_opt_f64_none();
	return tlw_opt_f64_some(v);
}

gchar *
tlw_str_trim(
	const gchar    *s
){
	gchar *copy;

	copy = g_strdup(s);
	return g_strstrip(copy);
}

gchar *
tlw_str_trim_start(
	const gchar    *s
){
	while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r')
		s++;
	return g_strdup(s);
}

gchar *
tlw_str_upper(
	const gchar    *s
){
	/*
	 * A Tallow string is bytes, but g_utf8_strup() needs valid UTF-8: a
	 * truncated sequence at the end makes it step over the terminator.
	 * Text that is not UTF-8 has only its ASCII letters mapped.
	 */
	if (!g_utf8_validate(s, -1, NULL))
		return g_ascii_strup(s, -1);
	return g_utf8_strup(s, -1);
}

gchar *
tlw_str_lower(
	const gchar    *s
){
	/* as in tlw_str_upper() */
	if (!g_utf8_validate(s, -1, NULL))
		return g_ascii_strdown(s, -1);
	return g_utf8_strdown(s, -1);
}

gchar *
tlw_str_replace(
	const gchar    *s,
	const gchar    *from,
	const gchar    *to
){
	GString *out;

	if (*from == '\0')
		return g_strdup(s);
	out = g_string_new(s);
	g_string_replace(out, from, to, 0);
	return g_string_free_and_steal(out);
}

gchar *
tlw_str_repeat(
	const gchar    *s,
	gint64          n
){
	GString *out;
	gint64 i;

	out = g_string_new(NULL);
	for (i = 0; i < n; i++)
		g_string_append(out, s);
	return g_string_free_and_steal(out);
}

gchar *
tlw_str_strip_prefix(
	const gchar    *s,
	const gchar    *prefix
){
	if (g_str_has_prefix(s, prefix))
		return g_strdup(s + strlen(prefix));
	return g_strdup(s);
}

gchar *
tlw_str_strip_suffix(
	const gchar    *s,
	const gchar    *suffix
){
	if (g_str_has_suffix(s, suffix))
		return g_strndup(s, strlen(s) - strlen(suffix));
	return g_strdup(s);
}

gchar *
tlw_str_basename(
	const gchar    *path
){
	return g_path_get_basename(path);
}

gchar *
tlw_str_dirname(
	const gchar    *path
){
	return g_path_get_dirname(path);
}

gchar *
tlw_str_path_join(
	const gchar    *a,
	const gchar    *b
){
	return g_build_filename(a, b, NULL);
}

gchar *
tlw_str_c_escape(
	const gchar    *s
){
	GString *out;
	const guchar *p;

	/*
	 * Escape for a C string literal. Unlike g_strescape() this keeps
	 * UTF-8 as it is and escapes '?' after '?' so a trigraph can never
	 * form. A byte that is no part of UTF-8 is escaped: compilers warn
	 * about one in a source file.
	 */
	out = g_string_sized_new(strlen(s) + 8);
	for (p = (const guchar *)s; *p != '\0'; p++) {
		switch (*p) {
		case '\\': g_string_append(out, "\\\\"); break;
		case '"':  g_string_append(out, "\\\""); break;
		case '\n': g_string_append(out, "\\n"); break;
		case '\t': g_string_append(out, "\\t"); break;
		case '\r': g_string_append(out, "\\r"); break;
		case '?':
			if (p[1] == '?')
				g_string_append(out, "?\\");
			else
				g_string_append_c(out, '?');
			break;
		default:
			if (*p >= 0x80 && (gint32)g_utf8_get_char_validated((const gchar *)p, -1) > 0) {
				gsize n = (gsize)g_utf8_skip[*p];

				g_string_append_len(out, (const gchar *)p, (gssize)n);
				p += n - 1;
			} else if (*p < 0x20 || *p >= 0x7f) {
				g_string_append_printf(out, "\\%03o", (guint)*p);
			} else {
				g_string_append_c(out, (gchar)*p);
			}
		}
	}
	return g_string_free_and_steal(out);
}

gchar *
tlw_str_dedent(
	const gchar    *s
){
	g_auto(GStrv) lines = NULL;
	GString *out;
	gsize common;
	gboolean have_common;
	guint i;
	guint n;
	guint first;

	/*
	 * Heredoc dedent: drop a leading newline right after the opening
	 * quotes, find the common leading whitespace of all non-blank lines
	 * (the closing-quote line counts, so its indent sets the margin) and
	 * strip it. A trailing whitespace-only line is removed.
	 */
	lines = g_strsplit(s, "\n", -1);
	n = g_strv_length(lines);
	first = (n > 0 && lines[0][0] == '\0') ? 1 : 0;
	common = 0;
	have_common = FALSE;
	for (i = first; i < n; i++) {
		gsize ws;
		const gchar *l;

		l = lines[i];
		ws = strspn(l, " \t");
		if (l[ws] == '\0' && i + 1 != n)
			continue;
		if (!have_common || ws < common)
			common = ws;
		have_common = TRUE;
	}
	out = g_string_new(NULL);
	for (i = first; i < n; i++) {
		const gchar *l;

		l = lines[i];
		/* the last line is the indentation before the closing quotes */
		if (i + 1 == n && l[strspn(l, " \t")] == '\0')
			break;
		if (strlen(l) >= common)
			g_string_append(out, l + common);
		else
			g_string_append(out, l + strspn(l, " \t"));
		g_string_append_c(out, '\n');
	}
	return g_string_free_and_steal(out);
}

GPtrArray *
tlw_str_split(
	const gchar    *s,
	const gchar    *sep
){
	GPtrArray *out;
	g_auto(GStrv) parts = NULL;
	guint i;

	out = g_ptr_array_new_with_free_func(g_free);
	if (*sep == '\0') {
		const gchar *p;

		for (p = s; *p != '\0'; p++)
			g_ptr_array_add(out, g_strndup(p, 1));
		return out;
	}
	parts = g_strsplit(s, sep, -1);
	for (i = 0; parts[i] != NULL; i++)
		g_ptr_array_add(out, g_strdup(parts[i]));
	return out;
}

GPtrArray *
tlw_str_lines(
	const gchar    *s
){
	GPtrArray *out;

	out = tlw_str_split(s, "\n");
	/* "a\nb\n" is two lines, not three */
	if (out->len > 0 && *(const gchar *)g_ptr_array_index(out, out->len - 1) == '\0')
		g_ptr_array_remove_index(out, out->len - 1);
	return out;
}

gchar *
tlw_str_join(
	GPtrArray      *parts,
	const gchar    *sep
){
	GString *out;
	guint i;

	out = g_string_new(NULL);
	for (i = 0; i < parts->len; i++) {
		if (i > 0)
			g_string_append(out, sep);
		g_string_append(out, (const gchar *)g_ptr_array_index(parts, i));
	}
	return g_string_free_and_steal(out);
}

static gint
cmp_str_ptr(
	gconstpointer   a,
	gconstpointer   b
){
	return strcmp(*(const gchar * const *)a, *(const gchar * const *)b);
}

void
tlw_str_array_sort(
	GPtrArray      *parts
){
	g_ptr_array_sort(parts, cmp_str_ptr);
}

GArray *
tlw_str_bytes(
	const gchar    *s
){
	GArray *a;
	gsize n;

	n = strlen(s);
	a = g_array_sized_new(FALSE, FALSE, sizeof(guint8), (guint)n);
	g_array_append_vals(a, s, (guint)n);
	return a;
}

gchar *
tlw_bytes_slice(
	GArray     *bytes,
	gint64      start,
	gint64      end
){
	clamp_range((gint64)bytes->len, &start, &end);
	/* an empty array may have no storage at all */
	if (bytes->data == NULL || end == start)
		return g_strdup("");
	return g_strndup((const gchar *)bytes->data + start, (gsize)(end - start));
}

gchar *
tlw_str_from_f64(
	gdouble     v
){
	gchar buf[G_ASCII_DTOSTR_BUF_SIZE];

	g_ascii_dtostr(buf, sizeof(buf), v);
	if (strchr(buf, '.') == NULL && strchr(buf, 'e') == NULL && strchr(buf, 'n') == NULL &&
	    strchr(buf, 'i') == NULL)
		return g_strdup_printf("%s.0", buf);
	return g_strdup(buf);
}

TlwOptU64
tlw_str_parse_u64_radix(
	const gchar    *s,
	gint64          radix
){
	guint64 v;
	gchar *end;

	if (s == NULL || *s == '\0' || radix < 2 || radix > 36 || *s == '-' || *s == '+')
		return tlw_opt_u64_none();
	errno = 0;
	v = g_ascii_strtoull(s, &end, (guint)radix);
	if (errno != 0 || *end != '\0')
		return tlw_opt_u64_none();
	return tlw_opt_u64_some(v);
}
