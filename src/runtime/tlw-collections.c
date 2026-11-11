/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * tlw-collections.c - array and map helpers.
 */

#ifndef TALLOW_RT_COMPILATION
#define TALLOW_RT_COMPILATION
#endif
#include "tallow-rt.h"

#include <string.h>

void
tlw_ptr_array_set(
	GPtrArray  *array,
	gint64      index,
	gpointer    value
){
	guint i;
	gpointer old;

	i = tlw_index(index, array->len);
	old = array->pdata[i];
	array->pdata[i] = value;
	/* free the replaced element the same way the array would; the
	 * free function is not public, so steal it through a remove of a
	 * placeholder slot */
	if (old != NULL && old != value) {
		g_ptr_array_add(array, old);
		g_ptr_array_remove_index(array, array->len - 1);
	}
}

gpointer
tlw_ptr_array_pop(
	GPtrArray  *array
){
	return g_ptr_array_steal_index(array, tlw_array_pop_check(array->len));
}

gpointer
tlw_ptr_array_last(
	GPtrArray  *array
){
	return g_ptr_array_index(array, tlw_array_pop_check(array->len));
}

void
tlw_ptr_array_insert(
	GPtrArray  *array,
	gint64      index,
	gpointer    value
){
	if (index < 0 || (guint64)index > (guint64)array->len)
		tlw_panic("insert index out of range");
	g_ptr_array_insert(array, (gint)index, value);
}

void
tlw_ptr_array_remove(
	GPtrArray  *array,
	gint64      index
){
	g_ptr_array_remove_index(array, tlw_index(index, array->len));
}

guint
tlw_array_pop_check(
	guint       len
){
	if (len == 0)
		tlw_panic("pop/last on an empty array");
	return len - 1;
}

GHashTable *
tlw_str_map_new(
	GDestroyNotify  value_free
){
	return g_hash_table_new_full(g_str_hash, g_str_equal, g_free, value_free);
}

GHashTable *
tlw_i64_map_new(
	GDestroyNotify  value_free
){
	return g_hash_table_new_full(tlw_i64_hash, tlw_i64_equal, g_free, value_free);
}

GPtrArray *
tlw_map_keys_sorted(
	GHashTable     *map
){
	GPtrArray *keys;
	GHashTableIter it;
	gpointer k;

	keys = g_ptr_array_sized_new(g_hash_table_size(map));
	g_hash_table_iter_init(&it, map);
	while (g_hash_table_iter_next(&it, &k, NULL))
		g_ptr_array_add(keys, k);
	tlw_str_array_sort(keys);
	return keys;
}

static gint
cmp_i64(
	gconstpointer   a,
	gconstpointer   b
){
	gint64 x;
	gint64 y;

	x = *(const gint64 *)a;
	y = *(const gint64 *)b;
	return (x > y) - (x < y);
}

GArray *
tlw_map_i64_keys_sorted(
	GHashTable     *map
){
	GArray *keys;
	GHashTableIter it;
	gpointer k;

	keys = g_array_sized_new(FALSE, FALSE, sizeof(gint64), g_hash_table_size(map));
	g_hash_table_iter_init(&it, map);
	while (g_hash_table_iter_next(&it, &k, NULL))
		g_array_append_val(keys, *(gint64 *)k);
	g_array_sort(keys, cmp_i64);
	return keys;
}

/* a C array of scalars -> GArray; NULL is empty */
GArray *
tlw_carray_to_garray(
	gpointer        data,
	gsize           n,
	gsize           elem_size,
	gboolean        steal
){
	GArray *a;

	a = g_array_sized_new(FALSE, TRUE, (guint)elem_size, (guint)n);
	if (data != NULL && n > 0)
		g_array_append_vals(a, data, (guint)n);
	if (steal)
		g_free(data);
	return a;
}

/* a C string array -> [str]; with steal the strings move over */
GPtrArray *
tlw_strv_to_array(
	gchar         **v,
	gssize          n,
	gboolean        steal
){
	GPtrArray *a;
	gsize count;
	gsize i;

	/* count a NULL-terminated vector */
	count = 0;
	if (v != NULL) {
		if (n >= 0)
			count = (gsize)n;
		else
			while (v[count] != NULL)
				count++;
	}
	a = g_ptr_array_new_full((guint)count, g_free);
	for (i = 0; i < count; i++) {
		if (steal)
			g_ptr_array_add(a, v[i]);
		else
			g_ptr_array_add(a, g_strdup(v[i]));
	}
	/* the container of a stolen vector (its strings now belong to a) */
	if (steal)
		g_free(v);
	return a;
}

/* a NULL-terminated borrowed view of a [str] */
gchar **
tlw_strv_borrow(
	GPtrArray      *a
){
	gchar **v;
	guint len;
	guint i;

	len = a != NULL ? a->len : 0;
	v = g_new0(gchar *, len + 1);
	for (i = 0; i < len; i++)
		v[i] = (gchar *)g_ptr_array_index(a, i);
	return v;
}
